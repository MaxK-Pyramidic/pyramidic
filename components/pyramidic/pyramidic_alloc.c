/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core — cold stream lifecycle.

Allocation (pyramidicCalloc/pyramidicRealloc/pyramidicFree), buffer allocate/free and
growth, and stream create/destroy live in this file so the hot DSP translation
unit stays compact. The output page pool and claim/truncate live in
pyramidic_output_pages.c. The audio inner loop (search, OLA, copy) never lives here.

Free-first contract: a setter rebuild frees the active set immediately; a failed
allocate leaves the stream invalid (outputBuffer == NULL) and the caller destroys
and recreates it.
*/

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* 8-byte base keeps packed 32-bit stereo word loads (u32_alias) aligned;
strict-alignment targets fault on a misaligned 4-byte load. */
#define PYRAMIDIC_ALIGNMENT 8

/* Aligned zero-initialising allocator. Rationale: posix_memalign then zero;
standard calloc does not guarantee the aligned base this allocator promises. */
void* pyramidicCalloc(int num, int size) {
  size_t total = (size_t)num * (size_t)size;
  if (total == 0) return NULL;
  void* ptr = NULL;
  if (posix_memalign(&ptr, PYRAMIDIC_ALIGNMENT, total) != 0) return NULL;
  memset(ptr, 0, total);
  return ptr;
}

/* Aligned realloc by copy-and-free. Rationale: copy-and-free preserves the
8-byte base that standard realloc does not guarantee. The live input/output
paths are paged and do not call this; it remains the aligned fallback for the
legacy contiguous growth path. */
void* pyramidicRealloc(void* p, int oldNum, int newNum, int size) {
  size_t newSize = (size_t)newNum * (size_t)size;
  size_t oldSize = (size_t)oldNum * (size_t)size;
  if (newSize == 0) { free(p); return NULL; }
  void* newPtr = NULL;
  if (posix_memalign(&newPtr, PYRAMIDIC_ALIGNMENT, newSize) != 0) return NULL;
  if (p != NULL && oldSize > 0) {
    memcpy(newPtr, p, oldSize < newSize ? oldSize : newSize);
  }
  free(p);
  return newPtr;
}

/* Releases one allocation; the product is malloc-only. */
void pyramidicFree(void* p) { free(p); }

/* freeActiveBuffersNow() — free the active buffer set immediately.
Releases the input page queues, output page queues, legacy input pointer,
downmix/downsample scratch, and skip3/skipN, then clears the active
pointers, size/counter fields, and pending input/output counts. Used by the
free-first setter rebuild, allocation-failure, and destroy paths. The stream
struct itself stays allocated; a stream freed here is invalid until
pyramidicAllocateStreamBuffers() succeeds again. Placed in PYRAMIDIC_COLD_SECTION to keep
stream teardown out of hot .flash.text upstream of DSP/codec libraries. */
static PYRAMIDIC_COLD_SECTION void freeActiveBuffersNow(pyramidicStream stream) {
  if (stream->inputBuffer != NULL) pyramidicFree(stream->inputBuffer);
  pyramidicInputPageListFree(stream->inputPageHead);
  pyramidicInputPageListFree(stream->inputPageFree);
  pyramidicOutputPageListFree(stream->outputPageHead);
  pyramidicOutputPageListFree(stream->outputPageFree);
  if (stream->downmixedFineSearch.downSampleBuffer != NULL)
    pyramidicFree(stream->downmixedFineSearch.downSampleBuffer);
  if (stream->downmixedFineSearch.downmixBuffer != NULL)
    pyramidicFree(stream->downmixedFineSearch.downmixBuffer);
  if (stream->skip3Buf != NULL) pyramidicFree(stream->skip3Buf);
  if (stream->skipNBuf != NULL) pyramidicFree(stream->skipNBuf);
  stream->inputBuffer = NULL;
  stream->outputBuffer = NULL;
  stream->inputPageHead = NULL;
  stream->inputPageTail = NULL;
  stream->inputPageFree = NULL;
  stream->outputPageHead = NULL;
  stream->outputPageTail = NULL;
  stream->outputPageFree = NULL;
  stream->skip3Buf = NULL;
  stream->skipNBuf = NULL;
  stream->pyrIncrValid = 0;
  stream->pyrIncrHead = 0;
  stream->pyrIncrAbsStart = 0;
  stream->downmixedFineSearch.downmixBuffer = NULL;
  stream->downmixedFineSearch.downSampleBuffer = NULL;
  stream->inputBufferSize = 0;
  stream->outputBufferSize = 0;
  stream->numInputSamples = 0;
  stream->numOutputSamples = 0;
  stream->inputPageFrames = 0;
  stream->inputPageCount = 0;
  stream->inputPageAlloc = 0;
  stream->inputPageHigh = 0;
  stream->inputPageCap = 0;
  stream->inputPagePool = 0;
  stream->outputPageCount = 0;
  stream->outputPageAlloc = 0;
  stream->outputPageHigh = 0;
  stream->outputWriteOff = 0;
  stream->skip3BufSize = 0;
  stream->skipNBufSize = 0;
}

/* Frees the active buffer set. Free-first: the setter rebuild frees the active
set immediately; pyramidicAllocateStreamBuffers() then either installs a full
new set or leaves the stream invalid (outputBuffer == NULL). Placed in
PYRAMIDIC_COLD_SECTION because it runs only on teardown or geometry change,
never on the audio hot path. */
PYRAMIDIC_COLD_SECTION void pyramidicFreeStreamBuffers(pyramidicStream stream) {
  freeActiveBuffersNow(stream);
}

/* Allocates all per-stream buffers for the current geometry and reallocates on
sample-rate or channel change. Returns 1 on success, 0 on failure (caller must
destroy the stream). Also resets the ring pointers, residues, and counters that
depend on geometry. Mono downmix is computed on the fly (no buffer).

Geometry (scalars, not buffers):
maxPeriod   = sampleRate / PYRAMIDIC_MIN_PITCH (65 Hz; 738 frames at 48 kHz)
maxRequired = 2 * maxPeriod, rounded up to the active advance lattice
(C = 3*floor(F/11025) on unified PYRAMID >=22.05 kHz; else gs = 1/2/3/4 on
the low-rate ladder; 1476 frames at 48 kHz)

Buffers and sizes:
input queue : no contiguous buffer; inputBuffer is NULL by design.
inputBufferSize = capPages * inputPageFrames frames, capPages =
ceil(maxRequired / inputPageFrames) + PYRAMIDIC_INPUT_RESERVE_PAGES
output queue: outputBuffer points to the current write page.
outputPageFrames = max(gs-rounded (maxPeriod + gs - 1), gs-rounded
half-window) frames; initial outputBufferSize = PYRAMIDIC_OUT_START_PAGES *
outputPageFrames
skip3Buf    : int16_t buffer allocated for PYR3/PYR4 lazy /2 scratch and the
unified PYRAMID eager s3 ring (>=22.05 kHz); skip3BufSize = maxRequired/3;
allocation = 2 * skip3BufSize + 8 entries. On PYRAMID the halves are the s3
ring main/mirror (k = C/3 entries per C-box). NULL/0 on FINE_ONLY and PYR2.
skipNBuf    : int16_t buffer allocated for all bands. On PYRAMID (>=22.05 kHz)
it holds the eager bC ring (skipNBufSize = maxRequired/C, C-snapped exact);
on the low-rate ladder it holds the skipN decimation ring (maxRequired/gs).
Allocation = 2 * skipNBufSize + 2*gs entries.

The 2x factor in the skip buffers is the mirror-write invariant: each entry
is written at [writeIdx] and [writeIdx + maxRequired/(gs or C)], so a read
window is contiguous from any ring head offset (no wrap, no bounds check).
Placed in PYRAMIDIC_COLD_SECTION to keep ~1.16 KB of one-shot buffer setup out
of hot .flash.text upstream of codecs. */
PYRAMIDIC_COLD_SECTION int pyramidicAllocateStreamBuffers(pyramidicStream stream, int sampleRate, int numChannels) {
  /* Gate: only mono (1) or stereo (2) are accepted, same as
  pyramidicCreateStream(). Larger values can reach this gate from a geometry
  change. On a bad numChannels, retry with the stream's last valid geometry
  (set at create time), so the setter becomes a no-op instead of leaving NULL
  buffers that would crash the next write. A freshly zeroed stream has
  numChannels == 0, so it returns 0 without recursing; recursion depth is at
  most 1. */
  if (numChannels != 1 && numChannels != 2) {
    if (stream->numChannels != 1 && stream->numChannels != 2) {
      return 0;
    }
    return pyramidicAllocateStreamBuffers(stream, stream->sampleRate, stream->numChannels);
  }
  /* Rationale: free-first rebuild. Allocation failure frees the partial new set
  and leaves the stream invalid (outputBuffer == NULL) with a failure code; the
  caller destroys and recreates it. There is no old set to restore. */
#define PYRAMIDIC_ALLOC_FAIL() do { \
    freeActiveBuffersNow(stream); \
    stream->lastFailCode = PYRAMIDIC_FAIL_NULL_BUFS; \
    return 0; \
  } while (0)
  int minPeriod = sampleRate / PYRAMIDIC_MAX_PITCH;
  int maxPeriod = sampleRate / PYRAMIDIC_MIN_PITCH;
  int maxRequired = 2 * maxPeriod;

  /* Search skip N is the ladder geometry, not an OLA reciprocal detail:
  <8 kHz FINE_ONLY 1; 8-<12 PYR2 2; 12-<16 PYR3 3; 16-<20 PYR4 4; 20 kHz+ the
  upstream rate/4000 (5..). Pyramid keeps rate/4000 for the field but uses the
  generalized C-box / s3 ring (C = 3*floor(F/11025)) with gs=3 crossfade snap. */
  int band = pyramidicSearchBand(sampleRate);
  int pitchSkip;
  switch (band) {
    case PYRAMIDIC_SEARCH_FINE_ONLY: pitchSkip = 1; break;
    case PYRAMIDIC_SEARCH_PYR2:      pitchSkip = 2; break;
    case PYRAMIDIC_SEARCH_PYR3:      pitchSkip = 3; break;
    case PYRAMIDIC_SEARCH_PYR4:      pitchSkip = 4; break;
    default:                     pitchSkip = sampleRate / PYRAMIDIC_AMDF_FREQ; break;
  }
  if (pitchSkip < 1) pitchSkip = 1;  // Defensive only: every band already yields >= 1.
  /* gs=3 is the crossfade/OLA snap grid for unified PYRAMID (>=22.05 kHz);
  gs=pitchSkip (1/2/3/4) on the low-rate ladder. The gs=1 rung uses
  direct-index paths because ceil(2^32/1) cannot be represented in uint32_t.
  The coarse advance lattice C = 3*floor(F/11025) (multiples 6..135) is
  separate from this crossfade grid (see snapGrid below). */
  int gs = (PYRAMIDIC_IS_PYRAMID_RATE(sampleRate) ? 3 : pitchSkip);

  /* Snap maxRequired to the active advance lattice: C on unified PYRAMID
  (multiple of 3, so also on the gs=3 crossfade grid), else gs. This keeps
  input and decimated buffers (skip3/skipN) in sync; without it, the last few
  input samples would have no decimated entry, breaking mirror-write. */
  int snapGrid = PYRAMIDIC_IS_PYRAMID_RATE(sampleRate)
      ? pyramidicCoarseSkip(sampleRate)
      : gs;
  maxRequired = snapGrid * ((maxRequired + snapGrid - 1) / snapGrid);

  /* Input: the read span is exactly maxRequired; speed-up, fractional, and
  deep-slow OLA reads all end at or before 2P, so no slowdown lookahead is
  reserved. Rationale: no contiguous input storage; pending input lives in the
  fixed-size input page ring and the DSP reads pages directly. inputBuffer stays
  NULL by design (the element API does not use a contiguous write path). */
  stream->inputBufferSize = 0;
  stream->inputBuffer = NULL;
  stream->inputPageHead = NULL;
  stream->inputPageTail = NULL;
  stream->inputPageFree = NULL;
  stream->inputPageFrames = 0;
  stream->inputPageCount = 0;
  stream->inputPageAlloc = 0;
  stream->inputPageHigh = 0;
  stream->inputPageCap = 0;
  stream->inputPagePool = 0;

  /* Paged output. Auto page = max(emit floor, gs * ceil(half / gs)) with
  half = ceil(W / 2): the page must hold the largest single emit (emit floor =
  the smallest gs-grid page that holds maxPeriod) and at least half a window. At
  48 kHz stereo the emit floor wins (741 frames). A nonzero
  PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS requests a gs-grid-rounded page of
  ceil(N * W / 2) frames, clamped up to that emit floor: N=1 equals auto, N=2
  equals one full window W. The initial capacity is PYRAMIDIC_OUT_START_PAGES
  pages, pre-allocated into the free list; the ring grows freely afterwards. */
  {
    int minPage = maxPeriod + (gs - 1);
    /* Unified advance lattice C: nearest-C advance snap plus carried residue
    can place A up to 2*period + C, so the largest single OLA emit N = A - period
    is at most maxPeriod + C. Pad the emit floor by C on PYRAMID (>=22.05 kHz). */
    if (PYRAMIDIC_IS_PYRAMID_RATE(sampleRate))
      minPage = maxPeriod + pyramidicCoarseSkip(sampleRate);
    int emitFloor = gs * ((minPage + gs - 1) / gs);
    int half = (maxRequired + 1) / 2;
    int halfPage = gs * ((half + gs - 1) / gs);
    int autoPage = (emitFloor > halfPage) ? emitFloor : halfPage;
    int halfWindows = PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS;
    int pageFrames;
    int startPages = PYRAMIDIC_OUT_START_PAGES;
    if (halfWindows <= 0) {
      pageFrames = autoPage;
    } else {
      /* ceil(N * W / 2) in frames: multiply before halving so an odd W does
      not inflate N=2 by a frame (12 kHz: W=369 -> 369, not 372). */
      int asked = (halfWindows * maxRequired + 1) / 2;
      pageFrames = gs * ((asked + gs - 1) / gs);
      if (pageFrames < emitFloor) pageFrames = emitFloor;
    }
    if (startPages < 1) startPages = 1;
    stream->outputPageFrames = pageFrames;
    stream->outputBufferSize = startPages * pageFrames;
  }
  stream->outputPageHead = NULL;
  stream->outputPageTail = NULL;
  stream->outputPageFree = NULL;
  stream->outputPageCount = 0;
  stream->outputPageAlloc = 0;
  stream->outputPageHigh = 0;
  stream->outputWriteOff = 0;
  {
    struct pyramidicOutputPage *list = NULL;
    int startPages = PYRAMIDIC_OUT_START_PAGES;
    if (startPages < 1) startPages = 1;
    for (int i = 0; i < startPages; i++) {
      struct pyramidicOutputPage *page = pyramidicOutputPageNew(stream, numChannels);
      if (page == NULL) {
        pyramidicOutputPageListFree(list);
        PYRAMIDIC_ALLOC_FAIL();
      }
      page->next = list;
      list = page;
    }
    stream->outputPageFree = list;
    stream->outputBuffer = list->data;
  }

  /* 16-bit mono downmix buffer evicted: the fine search downmixes packed stereo
  on the fly, so no buffer is allocated. */
  stream->downmixedFineSearch.downmixBuffer = NULL;

  /* Gate skip3Buf allocation to lazy-scratch bands (PYR3/PYR4) plus the unified
  PYRAMID eager s3 ring (>=22.05 kHz). FINE_ONLY/PYR2 never touch skip3Buf.
  On PYRAMID the 2x halves hold the s3 ring (main/mirror), sized
  maxRequired/3 = nC*k entries per half. */
  stream->skip3BufSize = 0;
  stream->skip3Buf = NULL;
  if (band == PYRAMIDIC_SEARCH_PYR3 || band == PYRAMIDIC_SEARCH_PYR4 ||
      band == PYRAMIDIC_SEARCH_PYRAMID) {
    /* Exact at gs=3 (PYR3) and C-snapped PYRAMID rates (= nC*k); elsewhere
    truncation covers 2*pMax scratch needs. +8 is a wrap guard margin (same
    role as +2*gs on skipNBuf). */
    stream->skip3BufSize = maxRequired / 3;
    stream->skip3Buf = (int16_t*)pyramidicCalloc(2 * stream->skip3BufSize + 8, sizeof(int16_t));
    if (stream->skip3Buf == NULL) {
      PYRAMIDIC_ALLOC_FAIL();
    }
  }

  /* Skip-N buffer: eager bC coarse box-mean ring on unified PYRAMID
  (>=22.05 kHz, skipNBufSize = maxRequired/C, C-snapped exact), or decimated
  block values on the low-rate ladder (<22.05 kHz, maxRequired/gs). The 2x
  skipNBufSize mirror keeps read windows contiguous; the +2*gs guard entries are
  deliberate minimal slack at the wrap. pyramidicFreeStreamBuffers() and
  pyramidicFlushStream() are NULL-safe. */
  stream->skipNBufSize =
      (band == PYRAMIDIC_SEARCH_PYRAMID)
          ? (maxRequired / pyramidicCoarseSkip(sampleRate))
          : (maxRequired / gs);
  stream->skipNBuf = (int16_t*)pyramidicCalloc(2 * stream->skipNBufSize + 2 * gs, sizeof(int16_t));
  if (stream->skipNBuf == NULL) {
    PYRAMIDIC_ALLOC_FAIL();
  }

  /* Geometry: pitchSkip, gridSnapSkip, and gridSnapInvMagic are computed here so
  every geometry change, whether at stream creation or via a geometry setter,
  goes through one place. */
  stream->pitchSkip = pitchSkip;
  stream->gridSnapSkip = gs;
  /* Granlund-Montgomery reciprocal: ceil(2^32 / gs). Usage:
  (value * gridSnapInvMagic) >> 32 = value / gs (integer division without a
  hardware divide). gs=1 is not representable: ceil(2^32/1) = 2^32 wraps to 0.
  Every gs=1 user (skipN fill, generic coarse bounds, grid snap) takes an
  explicit direct-index branch; magic stays 0 so an accidental use is loud rather
  than silently off-by-one. */
  stream->gridSnapInvMagic = (gs > 1)
      ? (uint32_t)pyramidicDiv64_32((1ULL << 32) + stream->gridSnapSkip - 1,
                                stream->gridSnapSkip)
      : 0;

  stream->sampleRate = sampleRate;
  stream->numChannels = numChannels;
  stream->minPeriod = minPeriod;
  stream->maxPeriod = maxPeriod;
  stream->maxRequired = maxRequired;
  /* Write-only in the core (no reader remains); kept to preserve the stream
  field layout. */
  stream->prevPeriod = 0;
  /* Ring/residue/counter reset: a geometry change invalidates buffered stream
  state; every setter follows this contract. */
  pyramidicResetPipelineState(stream);
  stream->numInputSamples = 0;
  stream->numOutputSamples = 0;
  /* Rationale: pre-allocate the page pool. Capacity is
  ceil(W / pageFrames) + PYRAMIDIC_INPUT_RESERVE_PAGES pages, fixed on this first
  ensure; later calls only top up the physical pool. Pages are small fixed
  blocks, so no single large contiguous allocation is needed. */
  if (!pyramidicInputPagesEnsureCapacity(stream, maxRequired)) {
    PYRAMIDIC_ALLOC_FAIL();
  }
  /* Rationale: a geometry change invalidates the cache. Fresh streams start at
  generation 1 with no pending frame (0 != 1, no false hit). */
  if (stream->searchGen == 0) stream->searchGen = 1;
  else stream->searchGen++;
  stream->pendingGen = 0;
  stream->pendingPeriod = 0;
  /* Rationale: outputBudget stays 0 from calloc until the pull element sets it;
  this path never resets it, so a manual width survives a reallocation. */
  stream->lastFailCode = PYRAMIDIC_FAIL_NONE;
  return 1;
#undef PYRAMIDIC_ALLOC_FAIL
}

/* Input-room check and grow hook. Rationale: the input ring is page-based, not
a contiguous realloc; capacity is fixed by the first ensure, so this call is a
post-create check rather than a grow. Keep noinline so the hot handlers do not
absorb the cold page path. */
int __attribute__((noinline)) pyramidicEnlargeInputBufferIfNeeded(pyramidicStream stream, int numSamples) {
  return pyramidicInputPagesEnsureCapacity(stream, stream->numInputSamples + numSamples);
}

/* Output-room check and grow hook. Hot core callers call
pyramidicOutputPagesEnsureCapacity() directly; placed in
PYRAMIDIC_COLD_SECTION so the cold room check does not keep an IRAM
trampoline. */
PYRAMIDIC_COLD_SECTION int pyramidicEnlargeOutputBufferIfNeeded(pyramidicStream stream, int numSamples) {
  return pyramidicOutputPagesEnsureCapacity(stream, numSamples);
}

/* Creates a new stream; supports mono (1-channel) and stereo (2-channel).
Placed in PYRAMIDIC_COLD_SECTION because one-shot creation is cold relative to
audio synthesis frames. */
PYRAMIDIC_COLD_SECTION pyramidicStream pyramidicCreateStream(int sampleRate, int numChannels) {
  /* Gate: Mono (1) or Stereo (2) ONLY */
  if (numChannels != 1 && numChannels != 2) {
    return NULL;
  }

  pyramidicStream stream = (pyramidicStream)pyramidicCalloc(1, sizeof(struct pyramidicStreamStruct));
  if (stream == NULL) {
    return NULL;
  }

  sampleRate = CLAMP(sampleRate, PYRAMIDIC_MIN_SAMPLE_RATE, PYRAMIDIC_MAX_SAMPLE_RATE);
  /* numChannels is already checked to be 1 or 2 (here and in
  pyramidicAllocateStreamBuffers). */

  if (!pyramidicAllocateStreamBuffers(stream, sampleRate, numChannels)) {
    /* Rationale: create owns destroy. allocate never destroys (setter-safe), so
    failure here must tear down and return NULL. */
    pyramidicDestroyStream(stream);
    return NULL;
  }
  /* Initialize defaults: speed, volume, and pitch at unity (1.0x). */
  stream->speed = 32768;     // Q15: 32768 = 1.0x
  stream->volume = 32768;    // Q15: 32768 = 1.0x
  /* Stub: exposed via pyramidicSetQuality API, but has no effect in the core. */
  stream->quality = 0;
  stream->pitchQ8 = 256;     // Q8: 256 = 1.0x
  stream->pitchInvQ8 = 256;  // Q8: 1/pitch; pyramidicSetSpeedQ15 derives effectiveSpeedQ15 from it.
  stream->effectiveSpeedQ15 = 32768;  // speed * pitchInv = 1.0x
  stream->skipRatioQ8 = 0;
  stream->skipRatioQ16 = 0;
  stream->skipFractionQ16 = 0;
  stream->skipRatioRem = 0;
  stream->skipCompAcc = 0;
  stream->skipCompThreshold = 0;
  stream->remSkipRatioQ16 = 0;
  stream->remSkipRatioRem = 0;
  stream->remSkipCompAcc = 0;
  stream->remSkipCompThreshold = 0;
  stream->remInsertRatioQ16 = 0;
  stream->remInsertRatioRem = 0;
  stream->remInsertCompAcc = 0;
  stream->remInsertCompThreshold = 0;
  /* Rationale: a zero pendingGen cannot false-hit: pyramidicAllocateStreamBuffers starts
  searchGen at 1 on a fresh stream. */
  stream->pendingGen = 0;
  stream->pendingPeriod = 0;
  stream->compactMode = pyramidicIsCompactMode(stream);
  /* Division of labor: pyramidicCreateStream() sets the speed/pitch/volume defaults
  above; pyramidicAllocateStreamBuffers() owns all geometry (pitchSkip, gridSnapSkip,
  gridSnapInvMagic). */

  return stream;
}

/* Destroys the stream and frees all per-stream buffers (input/output page
lists, downmix (always NULL), skip3/skipN). Free-first: a failed setter rebuild
left the stream invalid, so only the stream struct remains to free. Placed in
PYRAMIDIC_COLD_SECTION because one-shot teardown is cold relative to audio
synthesis frames. */
PYRAMIDIC_COLD_SECTION void pyramidicDestroyStream(pyramidicStream stream) {
  if (stream == NULL) return;
  freeActiveBuffersNow(stream);
  pyramidicFree(stream);
}

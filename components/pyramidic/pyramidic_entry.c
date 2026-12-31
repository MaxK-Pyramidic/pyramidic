/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core (this flat core is the only governing implementation). The
unified PSOLA orchestrator lives in
pyramidic_orchestrator.c; Hanning OLA kernels in pyramidic_ola.c; shared state in
pyramidic_state.c; pitch search split across
pyramidic_pitch.c (entry + shared coarse helpers), pyramidic_pitch_pyramid.c
(L0/L1/L2), pyramidic_pitch_refine.c (±2 fine), and pyramidic_pitch_generic.c
(generic and low-rate paths); the decimation ring fills in pyramidic_decimate.c;
paged I/O in pyramidic_input_pages.c and pyramidic_output_pages.c.

Three key innovations:

1. Unified PYRAMID search (rates >=22.05 kHz, up to the 500 kHz input
ceiling). C = 3*floor(F/11025) (F/3675 floored to a multiple of 3;
C = 6..135, k = C/3); 44.1/48 kHz are ordinary k=4, C=12 cases. The
ring holds bC C-frame coarse means plus k*s3 3-frame means per C-box.
L0 Coarse: AMDF over the bC means at skip C, full [minPeriod, maxPeriod].
Middle: unconditional q1+q3 masked AMDF step-6 search over the s3 ring
within a radius-2C candidate window (wide uint64 form above 48 kHz).
Fine: raw audio, no decimation; ±2 frames (±1 joint, ±2 directional).
Other rates (<22.05 kHz) use the LOW-RATE ladder: FINE_ONLY <8 kHz
(gs=1, no decimation, no refinement); PYR2 8–<12 kHz (2:1 coarse + fine);
PYR3 12–<16 kHz (3:1 coarse + lazy 2:1 middle + fine); PYR4 16–<22.05 kHz
(4:1 coarse + lazy 2:1 middle + fine).

2. Universal decimation grid (UDG). Evicts the upstream library's re-downsampling, where
overlapping search windows are re-sampled on every call. The
persistent ring is band-dependent: skipNBuf holds bC coarse means (C=3*k)
and skip3Buf holds k*s3 means on unified PYRAMID (>=22.05 kHz), while
skipNBuf holds N-frame block sums at gs=1/2/3/4 on the low-rate ladder
(<22.05 kHz) and skip3Buf doubles as lazy /2 scratch on PYR3/PYR4. Where
a fine stage runs, it is raw audio ±2 (no decimation).

3. Paged input/output buffering (core + element). The upstream library
keeps input in one contiguous, growable buffer
(initially W + reserve) and memmoves the tail after each consume; it
keeps output in one contiguous, growable buffer and memmoves the tail on
read. Pyramidic replaces both with fixed-size page blocks: input is a paged
queue the DSP reads directly (seek/peek/advance), with no W scratch, no
linearize step, and no per-consume memmove; output is a page FIFO
recycled through a free list and drained page by page. Page size and page
count are the heap knobs: they bound the core's allocation and, at the
2,048 B default, keep blocks small enough to avoid excessive heap
fragmentation. On the element side, a feed/process split plus
pyramidicInputBacklog() lets the element feed the decoder ring straight into
the core tail page and drain output pages straight to the sink, removing
the staging copy. This is a core + element change: the element API
adaptation is paid to remove large contiguous buffers and staging copies
on embedded targets.

Secondary refinements ride on the pyramid's safety net and are not standalone
innovations: w3 window (L2 stretch matcher), two-stage 896/499 mid-flight
gating, and ±1/±2 event refinement. Details live beside the code in the
pyramidic_pitch* units.

All C innovations live here. ISA-specific exploits, if any are ever needed,
are added as extra flat source files listed in the build recipes.
No ISA exploit is required: the C core can stand alone.
*/

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Read-only: returns the logical input queue capacity in audio frames (one
sample per channel), frozen at stream creation. Callers using the manual
feed/process API bound pyramidicFeedShortToStream() to
pyramidicInputCapacity(stream) - pyramidicInputBacklog(stream). Returns 0 for
a NULL stream or one whose buffers were invalidated. IRAM-pinned to match
pyramidicInputBacklog(). */
IRAM_ATTR int pyramidicInputCapacity(pyramidicStream stream) {
  if (stream == NULL || stream->outputBuffer == NULL) return 0;
  return stream->inputBufferSize;
}

/* Read-only: returns how many input audio frames (one sample per channel) are
pending in the core's input page queue (the input buffer pages). It counts
input only; output frames waiting in the output page FIFO are reported by
pyramidicSamplesAvailable(), not here. It does not consume or change the queue.
The element uses this count to size its feed and to decide when to process
or stop reading upstream, so the input queue does not grow without bound.
Kept non-static because the element is a separate TU and calls it directly. */
IRAM_ATTR int pyramidicInputBacklog(pyramidicStream stream) {
  if (stream == NULL) return 0;
  return stream->numInputSamples;
}

/* Reads short frames from the paged output FIFO. Output is a live FIFO of
fixed-size pages. A fully read page, or one dropped by truncation, is unlinked
and recycled via pyramidicOutputPageUnlinkHead(): the page and its data buffer
are kept, and the page sits on the free list, so the next pyramidicOutputPageNew()
reuses both without allocating or freeing. That keeps the steady-state output
path allocation-free and avoids heap churn, fragmentation, and allocation
failure while producing output on embedded targets; the pool grows only when
the free list is empty, and pages are freed at stream close. numOutputSamples
is the logical pending across all pages. */
int pyramidicReadShortFromStream(pyramidicStream stream, short* samples, int maxSamples) {
  int numChannels;  // shorts per frame: 1 mono, 2 stereo
  int total = 0;    // frames delivered
  if (stream == NULL || samples == NULL || maxSamples <= 0) return 0;  // invalid request
  numChannels = stream->numChannels;  // cache: avoid a field load per frame

  /* Keep copying while the caller still has room and the stream still has
  pending output. numOutputSamples is the logical pending across all pages. */
  while (maxSamples > 0 && stream->numOutputSamples > 0) {
    struct pyramidicOutputPage *p = stream->outputPageHead;  // oldest page: the only readable one
    int avail;  // unread frames left in this head page
    int n;      // frames to copy from this page in this iteration
    if (p == NULL) break;  // defensive: no page to read
    avail = p->fill - p->readOff;  // written frames minus frames already read
    if (avail <= 0) {
      /* Empty page (possible after a truncate boundary): drop it. */
      pyramidicOutputPageUnlinkHead(stream, p);
      continue;  // try the next page
    }
    n = avail;  // start with all unread frames in this page
    if (n > maxSamples) n = maxSamples;  // but never more than the caller asked for
    memcpy(samples, p->data + p->readOff * numChannels,
           (size_t)n * sizeof(short) * numChannels);
    p->readOff += n;
    stream->numOutputSamples -= n;
    total += n;
    maxSamples -= n;
    samples += n * numChannels;  // advance the output pointer
    if (p->readOff >= p->fill) {
      /* Page fully consumed: unlink and recycle, same as the empty-page path. */
      pyramidicOutputPageUnlinkHead(stream, p);
    }
  }
  return total;
}

/* Top-level DSP pass over the queued input pages, called after the input is
fed (the element's
feed/process split, or the public write wrapper). The primary path is
pitch-synchronous time stretching: pyramidicChangeSpeed() (in pyramidic_orchestrator.c) runs
the band's pitch search (unified pyramid at >=22.05 kHz; low-rate ladder
otherwise) and overlap-add (in pyramidic_ola.c). The unity-speed case
(effectiveSpeedQ15 == 32768) is the exception: no time-stretching; it delegates
to pyramidicCopyInputToOutput(), which applies volume scaling when stream->volume != 32768
and a plain memcpy otherwise. noinline: keeps the top-level dispatcher isolated
from callee instruction footprints to avoid I-cache thrashing. */
IRAM_ATTR int __attribute__((noinline)) pyramidicProcessStreamInput(pyramidicStream stream) {
  int ok = 1;

  if (stream == NULL) return 0;
  if (stream->outputBuffer == NULL) {  // invalid: no buffers after a free-first setter/rebuild
    printf("CRITICAL ERROR: Stream buffers corrupted!\n");
    stream->lastFailCode = PYRAMIDIC_FAIL_NULL_BUFS;
    return 0;
  }
  stream->lastFailCode = PYRAMIDIC_FAIL_NONE;  // assume success; a failing branch overwrites this

  /* Capped synthesis: pause mid-OLA, resume next pass (crucial at high input
  rates). */
  stream->compactMode = pyramidicIsCompactMode(stream);

  /* One DSP pass: time-stretch the backlog unless speed is unity, in which
  case copy input straight to output. */
  if (__builtin_expect(stream->effectiveSpeedQ15 != 32768, 1)) {
    if (!pyramidicChangeSpeed(stream)) {
      if (stream->lastFailCode == PYRAMIDIC_FAIL_NONE) {
        stream->lastFailCode = (stream->numChannels == 1)
            ? PYRAMIDIC_FAIL_CHANGE_MONO
            : PYRAMIDIC_FAIL_CHANGE_STEREO;
      }
      ok = 0;
    }
  } else {  // unity: copy, no stretch
    if (!pyramidicCopyInputToOutput(stream, stream->numInputSamples)) {
      stream->lastFailCode = PYRAMIDIC_FAIL_COPY_OUT;
      ok = 0;
    }
  }

  return ok;  // input pages already advanced as consumed; nothing to unwind
}

/* Rationale: feed-only half of the public write. The caller adds frames here,
then runs the DSP pass separately through pyramidicProcessStream();
pyramidicWriteShortToStream is add+process in one call. Splitting the halves
leaves the public path and all DSP math unchanged, and lets a caller separate
input top-up from a long DSP pass.
Appends into the paged input ring, not a contiguous buffer. Capacity is
frozen at the first ensure: an append past the cap fails, the ring never
grows mid-stream, so the caller must bound numSamples by free space
(pyramidicInputCapacity(stream) - pyramidicInputBacklog(stream)).
Returns 1 on success, 0 on invalid stream, over-cap append, or allocation
failure. */
IRAM_ATTR int pyramidicFeedShortToStream(pyramidicStream stream, const short* samples, int numSamples) {
  /* Rationale: fail fast on an invalid stream: NULL, or buffers freed by a
  free-first setter (no geometry to append into). */
  if (stream == NULL) return 0;
  if (stream->outputBuffer == NULL) {
    stream->lastFailCode = PYRAMIDIC_FAIL_NULL_BUFS;
    return 0;
  }
  if (numSamples == 0) return 1;
  /* Ensure capacity; frozen at first call, no mid-stream growth. */
  if (!pyramidicEnlargeInputBufferIfNeeded(stream, numSamples)) return 0;
  /* Rationale: fill the tail page(s) from the source, linking a fresh or
  recycled page whenever the tail is full. Capacity is already ensured
  above; an over-cap append is a hard GROW_IN fail, never a grow. Sample
  accounting stays with the caller. */
  if (!pyramidicInputPagesAppend(stream, samples, numSamples)) return 0;
  /* Count appended frames; pyramidicInputBacklog() returns this. */
  pyramidicUpdateNumInputSamples(stream, numSamples);
  return 1;
}

/* Rationale: process-only half of the feed/process split. Runs one DSP pass
over the queued input; the feed half is pyramidicFeedShortToStream().
Why the wrapper: pyramidicProcessStreamInput() is emitted static,
IRAM-pinned, and noinline (I-cache firewall) in single-TU builds, so it
cannot be linked from another translation unit. The element and flush units
are separate TUs and need a non-static process entry; this thin exported name
is it. Keeping callers off the process entry also lets the orchestrator be
renamed or split without touching them.
Returns 1 on success; 0 on failure, with lastFailCode set when the stream is
non-NULL.
IRAM: both this wrapper and pyramidicProcessStreamInput() are IRAM_ATTR-pinned. */
IRAM_ATTR int pyramidicProcessStream(pyramidicStream stream) {
  return pyramidicProcessStreamInput(stream);
}

/* Rationale: pending-output count; the element's drain predicate is its primary
in-tree caller. The count is the logical pending across all output pages, i.e.
stream->numOutputSamples. */
int pyramidicSamplesAvailable(pyramidicStream stream) {
  return stream->numOutputSamples;
}

/* Public short write. Rationale: the paged core has no contiguous input buffer
to append to, so this adapter routes the public write API through the page
ring: pyramidicFeedShortToStream() adds up to the current free capacity,
pyramidicProcessStream() runs a pass, and the loop repeats until all input is
consumed. numSamples == 0 still runs one pass. Returns 1 on success; 0 on
invalid stream, feed/process failure, or no room after a drain. Cold: the
element hot path never calls it (it feeds pages directly); the public API
path, PC harness, and offline bench do. */
PYRAMIDIC_COLD_SECTION int pyramidicWriteShortToStream(pyramidicStream stream, const short* samples, int numSamples) {
  /* Rationale: fail fast on an invalid stream: NULL, or buffers freed by a
  free-first setter (no geometry to write into). */
  if (stream == NULL) return 0;
  if (stream->outputBuffer == NULL) {
    stream->lastFailCode = PYRAMIDIC_FAIL_NULL_BUFS;
    return 0;
  }
  /* Zero-length write: add nothing, then process. */
  if (numSamples == 0) return pyramidicProcessStream(stream);
  while (numSamples > 0) {
    int room = stream->inputBufferSize - stream->numInputSamples;  // free frames before the cap
    if (room <= 0) {
      if (!pyramidicProcessStream(stream)) return 0;  // drain a pass to make room
      room = stream->inputBufferSize - stream->numInputSamples;
      if (room <= 0) return 0;  // no progress after a drain: fail, do not spin
    }
    int chunk = (numSamples < room) ? numSamples : room;  // never exceed the cap
    if (!pyramidicFeedShortToStream(stream, samples, chunk)) return 0;
    samples += chunk * stream->numChannels;
    numSamples -= chunk;
    if (!pyramidicProcessStream(stream)) return 0;  // run a pass on the new chunk
  }
  return 1;
}

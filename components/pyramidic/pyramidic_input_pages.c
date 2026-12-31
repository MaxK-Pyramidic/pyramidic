/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Paged core input.

The core input is a ring of fixed-size pages. The DSP reads page runs directly
(seek/peek/advance): no W scratch and no linearize step. The element feeds whole
frames into the ring and the orchestrators advance the head as input is
consumed. No DSP math, element API, or gulp staging change lives here.

Geometry knobs (compile-time; single definitions in pyramidic_internal.h):
PYRAMIDIC_INPUT_PAGE_BYTES     page size in bytes (product default 2,048; app
range 512..16,384)
PYRAMIDIC_INPUT_RESERVE_PAGES  extra capacity pages R above W (product default
3; app range 0..16)
Capacity is frozen at the first ensure: capPages = wp + R, where wp is the W page
count (W is a hard floor by construction). The physical pool is capPages + 1 data
pages (the spare absorbs head-page slack); inputBufferSize is the logical
capacity capPages x pageFrames, the element's feed limit and the append guard. An
over-cap append/feed is a hard PYRAMIDIC_FAIL_GROW_IN failure: capacity never grows
mid-stream and there is no autogrowth branch. */

#include <stdlib.h>
#include <string.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Frames that fit one page at the stream's channel count, clamped to at least
one so pageFrames stays valid for every later division. */
static int inputPageFramesFor(pyramidicStream stream) {
  int frameBytes = (int)sizeof(short) * stream->numChannels;
  int frames = PYRAMIDIC_INPUT_PAGE_BYTES / frameBytes;
  if (frames < 1) frames = 1;
  return frames;
}

/* Rationale: the ensure path must add a NEW block; the free-list pop helper
below would hand back a recycled page and leave the pool short. Keep allocation
and pop apart. The pool is a hard wall: page takes never allocate past
capPages + 1, even if the feed gate is bypassed. */
static struct pyramidicInputPage *inputPageAllocNew(pyramidicStream stream) {
  struct pyramidicInputPage *p;
  int frameBytes;
  if (stream->inputPagePool > 0 &&
      stream->inputPageAlloc >= stream->inputPagePool) {
    return NULL;
  }
  p = (struct pyramidicInputPage *)pyramidicCalloc(1, (int)sizeof(*p));
  if (p == NULL) return NULL;
  frameBytes = (int)sizeof(short) * stream->numChannels;
  p->data = (short *)pyramidicCalloc(stream->inputPageFrames, frameBytes);
  if (p->data == NULL) {
    pyramidicFree(p);
    return NULL;
  }
  stream->inputPageAlloc++;
  return p;
}

/* Rationale: same free-list pattern as the output pages. A page block is
allocated once and recycled forever; data pages never shrink. */
static struct pyramidicInputPage *inputPageNew(pyramidicStream stream) {
  struct pyramidicInputPage *p = stream->inputPageFree;
  if (p != NULL) {
    stream->inputPageFree = p->next;
    p->next = NULL;
    p->off = 0;
    p->fill = 0;
    return p;
  }
  return inputPageAllocNew(stream);
}

/* Rationale: recycle a consumed page into the free list, clearing its fill and
offset for the next take; the data block is kept and reused, never freed. */
static void inputPageRecycle(pyramidicStream stream, struct pyramidicInputPage *p) {
  p->next = stream->inputPageFree;
  stream->inputPageFree = p;
  p->off = 0;
  p->fill = 0;
}

/* Rationale: destroy/park paths own whole chains; the queued ring and the free
list are each released with this helper. */
PYRAMIDIC_COLD_SECTION void pyramidicInputPageListFree(struct pyramidicInputPage *p) {
  while (p != NULL) {
    struct pyramidicInputPage *next = p->next;
    if (p->data != NULL) pyramidicFree(p->data);
    pyramidicFree(p);
    p = next;
  }
}

/* Freeze the page geometry on the first ensure. Capacity is
capPages = wp + PYRAMIDIC_INPUT_RESERVE_PAGES, where wp = ceil(W / pageFrames) is the
W floor. Later calls only top the physical pool up to capPages + 1 and never
raise capPages: no autogrowth branch. needFrames is accepted for call
compatibility but cannot enlarge capacity; the append/write-view guard rejects
an over-cap ask. inputBufferSize is the logical capacity capPages x pageFrames:
the element's feed limit and the append guard. */
int pyramidicInputPagesEnsureCapacity(pyramidicStream stream, int needFrames) {
  int pageFrames;
  int wp;
  int capPages;
  int targetPool;
  if (stream == NULL) return 0;
  (void)needFrames;  // accepted for call compatibility; it cannot add capacity
  if (stream->inputPageFrames <= 0) {
    stream->inputPageFrames = inputPageFramesFor(stream);
  }
  pageFrames = stream->inputPageFrames;
  wp = (stream->maxRequired + pageFrames - 1) / pageFrames;  // ceil(W / pageFrames): W floor
  if (stream->inputPageCap <= 0) {
    capPages = wp + PYRAMIDIC_INPUT_RESERVE_PAGES;  // W floor plus reserve, frozen here
    if (capPages < 1) capPages = 1;
    stream->inputPageCap = capPages;
  }
  capPages = stream->inputPageCap;
  targetPool = capPages + 1;  // one spare page absorbs head-page slack
  /* Defensive: a cap shrink cannot free pages that are already allocated. */
  if (targetPool < stream->inputPageAlloc) targetPool = stream->inputPageAlloc;
  stream->inputPagePool = targetPool;
  while (stream->inputPageAlloc < targetPool) {
    struct pyramidicInputPage *p = inputPageAllocNew(stream);
    if (p == NULL) {
      stream->lastFailCode = PYRAMIDIC_FAIL_GROW_IN;
      return 0;
    }
    p->next = stream->inputPageFree;
    stream->inputPageFree = p;
  }
  stream->inputBufferSize = capPages * pageFrames;  // logical feed limit and append guard
  return 1;
}

/* Append frames to the tail page, taking fresh pages as needed. Capacity was
ensured by the caller (pyramidicEnlargeInputBufferIfNeeded); the internal ensure is a
cheap defensive repeat for direct callers. The feed limit is a hard gate: an
over-cap append fails loud instead of growing past the logical capacity (the
element's free-space accounting prevents this in normal operation). */
int pyramidicInputPagesAppend(pyramidicStream stream, const short *samples, int numSamples) {
  int numChannels;
  if (numSamples <= 0) return 1;
  if (!pyramidicInputPagesEnsureCapacity(stream,
                                     stream->numInputSamples + numSamples)) {
    return 0;  // pool top-up only; capacity was frozen at create
  }
  if (stream->numInputSamples + numSamples > stream->inputBufferSize) {
    stream->lastFailCode = PYRAMIDIC_FAIL_GROW_IN;  // hard feed limit, no mid-stream growth
    return 0;
  }
  numChannels = stream->numChannels;
  while (numSamples > 0) {
    struct pyramidicInputPage *tail = stream->inputPageTail;
    int room;
    int n;
    if (tail == NULL || tail->fill >= stream->inputPageFrames) {
      tail = inputPageNew(stream);  // tail room or a recycled pool page
      if (tail == NULL) {
        stream->lastFailCode = PYRAMIDIC_FAIL_GROW_IN;
        return 0;
      }
      if (stream->inputPageTail != NULL) {
        stream->inputPageTail->next = tail;
      } else {
        stream->inputPageHead = tail;
      }
      stream->inputPageTail = tail;
      stream->inputPageCount++;
    }
    room = stream->inputPageFrames - tail->fill;
    n = (numSamples < room) ? numSamples : room;
    memcpy(tail->data + tail->fill * numChannels, samples,
           (size_t)n * sizeof(short) * numChannels);  // frame-atomic tail copy
    tail->fill += n;
    samples += n * numChannels;
    numSamples -= n;
  }
  if (stream->inputPageHigh < stream->inputPageCount) {
    stream->inputPageHigh = stream->inputPageCount;  // page high-water mark
  }
  return 1;
}

/* Zero-copy feed view: expose the tail page's free space so the element can read
the decoder ring straight into the core input. The view takes the page (tail room
or a fresh/recycled page); the commit advances the fill, and the caller owns the
input count. A view without a commit leaves an empty tail page, and the next view
reuses it, so no data or geometry is lost. freeFrames is the remaining logical
capacity (inputBufferSize - queued), the same hard gate as
pyramidicInputPagesAppend. */
IRAM_ATTR int pyramidicInputPagesWriteView(pyramidicStream stream, int maxFrames, short **ptr,
                             int *frames) {
  struct pyramidicInputPage *tail;
  int freeFrames;
  int room;
  if (ptr != NULL) *ptr = NULL;
  if (frames != NULL) *frames = 0;
  if (stream == NULL || ptr == NULL || frames == NULL || maxFrames <= 0) {
    return 0;
  }
  if (stream->inputPageFrames <= 0) {
    stream->inputPageFrames = inputPageFramesFor(stream);
  }
  freeFrames = stream->inputBufferSize - stream->numInputSamples;  // remaining logical capacity
  if (freeFrames <= 0) return 0;
  if (maxFrames > freeFrames) maxFrames = freeFrames;  // cap the offer at the gate
  tail = stream->inputPageTail;
  if (tail == NULL || tail->fill >= stream->inputPageFrames) {
    tail = inputPageNew(stream);
    if (tail == NULL) {
      stream->lastFailCode = PYRAMIDIC_FAIL_GROW_IN;
      return 0;
    }
    if (stream->inputPageTail != NULL) {
      stream->inputPageTail->next = tail;
    } else {
      stream->inputPageHead = tail;
    }
    stream->inputPageTail = tail;
    stream->inputPageCount++;
  }
  room = stream->inputPageFrames - tail->fill;
  if (room > maxFrames) room = maxFrames;
  if (room <= 0) return 0;
  *ptr = tail->data + tail->fill * stream->numChannels;  // tail free space, whole frames
  *frames = room;
  return 1;
}

/* Commit frames read into the view. Rejects an over-fill or an over-cap commit
instead of corrupting the page chain. The caller owns sample accounting
(pyramidicUpdateNumInputSamples), so the append path keeps its own. */
IRAM_ATTR int pyramidicInputPagesCommit(pyramidicStream stream, int frames) {
  struct pyramidicInputPage *tail;
  if (stream == NULL || frames <= 0) return 1;
  tail = stream->inputPageTail;
  if (tail == NULL) return 0;
  if (frames > stream->inputPageFrames - tail->fill) return 0;  // never overfill the page
  /* Never exceed capacity. */
  if (frames > stream->inputBufferSize - stream->numInputSamples) return 0;
  tail->fill += frames;
  if (stream->inputPageHigh < stream->inputPageCount) {
    stream->inputPageHigh = stream->inputPageCount;
  }
  return 1;
}

/* Page-aware DSP source view. A run points at a contiguous frame run inside one
page; frameOffset is relative to the ring head (the oldest unconsumed frame).
Kernels read run-by-run, so the inner loops stay contiguous and no W window is
materialized. Marked noinline to prevent over-inlining Seek into
pyrIncrDecimAppend and pyramidicRefineSkip3Winner. */
IRAM_ATTR void __attribute__((noinline)) pyramidicInputPagesSeek(pyramidicStream stream, int frameOffset, pyramidicInputRun *run) {
  struct pyramidicInputPage *p = stream->inputPageHead;
  int remaining = frameOffset;
  run->channels = stream->numChannels;
  run->page = NULL;
  run->off = 0;
  run->left = 0;
  run->ptr = NULL;
  while (p != NULL) {
    int off = (p == stream->inputPageHead) ? p->off : 0;
    int avail = p->fill - off;
    if (avail < 0) avail = 0;
    if (remaining < avail) {
      run->page = p;
      run->off = off + remaining;
      run->left = avail - remaining;
      run->ptr = p->data + run->off * run->channels;
      return;
    }
    remaining -= avail;
    p = p->next;
  }
}

/* pyramidicInputPagesPeek() is static inline in pyramidic_internal.h. */

IRAM_ATTR void pyramidicInputPagesAdvance(pyramidicInputRun *run, int frames) {
  /* Rationale: advance may span more than one page (e.g. the skipped group tail
  in the skip fills). Consume run-by-run and leave run->left > 0 whenever a
  following non-empty page exists so callers checking Peek() never see 0 early. */
  if (frames <= 0) return;
  while (run->page != NULL) {
    if (run->left > 0) {
      int n = (frames < run->left) ? frames : run->left;
      run->off += n;
      run->left -= n;
      run->ptr += (size_t)n * run->channels;
      frames -= n;
      if (run->left > 0) return;
    }
    struct pyramidicInputPage *p = run->page->next;
    while (p != NULL && p->fill <= 0) p = p->next;  // skip pages with no data
    run->page = p;
    run->off = 0;
    if (p == NULL) {
      run->left = 0;
      run->ptr = NULL;
      return;
    }
    run->left = p->fill;
    run->ptr = p->data;
    if (frames <= 0) return;
  }
}

/* Copy from an existing run cursor and advance it. Used for short reads
(skip-fill groups, search init) that would otherwise re-seek from the head.
Marked noinline to prevent over-inlining ReadRun into pyrIncrDecimAppend and
pyramidicRefineSkip3Winner. */
IRAM_ATTR void __attribute__((noinline)) pyramidicInputPagesReadRun(pyramidicInputRun *run, short *dst, int numSamples) {
  int remaining = numSamples;
  while (remaining > 0) {
    int n = 0;
    const short *p = pyramidicInputPagesPeek(run, &n);
    if (n <= 0) {
      memset(dst, 0, (size_t)remaining * sizeof(short) * run->channels);  // underrun zero-fill
      return;
    }
    if (n > remaining) n = remaining;
    memcpy(dst, p, (size_t)n * sizeof(short) * run->channels);
    dst += n * run->channels;
    remaining -= n;
    pyramidicInputPagesAdvance(run, n);
  }
}

/* Copy an arbitrary span across page runs, seeking fresh from the ring head.
Used by the slowdown copy path, which starts at an arbitrary frame offset.
Tradeoff: marked noinline and delegated to Seek + ReadRun rather than inlining
into handleSlowDown(); avoids +108 B handleSlowDown IRAM bloat and
~60 B duplicate loop at a ~6-12 cycle/period cost on slowdown (<= 1.0x), with
zero impact on speed-up (> 1.0x). */
IRAM_ATTR void __attribute__((noinline)) pyramidicInputPagesCopyTo(
    pyramidicStream stream, int frameOffset, short *dst, int numSamples) {
  pyramidicInputRun run;
  pyramidicInputPagesSeek(stream, frameOffset, &run);
  pyramidicInputPagesReadRun(&run, dst, numSamples);
}

/* Page-aware pyramidicRemoveInputSamples: advance the head by consumed frames and recycle
emptied pages. No memmove; the scratch remainder is re-gathered from the same
ring head on the next process call. */
IRAM_ATTR void pyramidicInputPagesConsume(pyramidicStream stream, int numSamples) {
  int remaining = numSamples;
  while (remaining > 0 && stream->inputPageHead != NULL) {
    struct pyramidicInputPage *p = stream->inputPageHead;
    int avail = p->fill - p->off;
    if (avail > 0) {
      int n = (remaining < avail) ? remaining : avail;
      p->off += n;
      remaining -= n;
      if (p->off < p->fill) break;
    }
    stream->inputPageHead = p->next;
    if (stream->inputPageHead == NULL) stream->inputPageTail = NULL;
    stream->inputPageCount--;
    inputPageRecycle(stream, p);  // emptied block returns to the free list
  }
}

/* Drop all queued data (flush/reset paths) while keeping the pool for reuse. */
PYRAMIDIC_COLD_SECTION void pyramidicInputPagesReset(pyramidicStream stream) {
  struct pyramidicInputPage *p = stream->inputPageHead;
  while (p != NULL) {
    struct pyramidicInputPage *next = p->next;
    inputPageRecycle(stream, p);
    p = next;
  }
  stream->inputPageHead = NULL;
  stream->inputPageTail = NULL;
  stream->inputPageCount = 0;
}

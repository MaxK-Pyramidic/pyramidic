/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic output paging — page pool, claim/truncate, and room checks. The page
FIFO grows on demand and recycles blocks; the DSP hot path takes contiguous runs
from the current page and never spans a page boundary. */

#include <stddef.h>
#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Output page pool: fixed-size pages are linked in a FIFO while queued and
recycled through a free list. Page capacity is sized to hold the largest single
emit, so an emit never spans pages; sizing is set in pyramidicAllocateStreamBuffers(). */

/* pyramidicOutputPageNew() — return an empty output page:
- pop one from stream->outputPageFree, or allocate a new page struct;
- reset next/fill/readOff;
- allocate data (stream->outputPageFrames * channels shorts) on first use,
incrementing outputPageAlloc.
The caller owns the returned page: the emit paths link it into the output FIFO
and update outputPageCount/outputPageHigh/outputBuffer; pyramidicAllocateStreamBuffers()
preallocates pages into the free list. This function does none of that queue
bookkeeping.
Requires stream->outputPageFrames to be set by pyramidicAllocateStreamBuffers().
Returns NULL on allocation failure; a page whose data allocation failed is
returned to the free list. */
IRAM_ATTR struct pyramidicOutputPage *pyramidicOutputPageNew(pyramidicStream stream, int channels) {
  struct pyramidicOutputPage *p = stream->outputPageFree;  // recycled page, if any
  if (p != NULL) {
    stream->outputPageFree = p->next;                  // pop from the free list
  } else {
    p = (struct pyramidicOutputPage *)pyramidicCalloc(1, (int)sizeof(*p));  // fresh page struct
    if (p == NULL) return NULL;                        // page-struct allocation failed
  }
  p->next = NULL;       // not linked yet; the caller links it
  p->fill = 0;          // empty page: no valid frames
  p->readOff = 0;       // consumer starts at the first frame
  if (p->data == NULL) {
    int frameBytes = (int)sizeof(short) * channels;    // bytes per audio frame
    p->data = (short *)pyramidicCalloc(stream->outputPageFrames, frameBytes);  // data page
    if (p->data == NULL) {
      p->next = stream->outputPageFree;                // return page to the free list
      stream->outputPageFree = p;
      return NULL;                                     // data allocation failed
    }
    stream->outputPageAlloc++;                         // count allocated data pages
  }
  return p;                                            // ready; caller links/counts
}

/* pyramidicOutputPageListFree() — free a chain of output pages and their data buffers.
Follows p->next and frees data before the page struct. Used for live, free-page,
and partial-allocation chains; the caller must detach the chain and clear the
owning stream pointers/counters. */
PYRAMIDIC_COLD_SECTION void pyramidicOutputPageListFree(struct pyramidicOutputPage *p) {
  while (p != NULL) {                          // walk the whole chain
    struct pyramidicOutputPage *next = p->next;    // save next before freeing p
    if (p->data != NULL) pyramidicFree(p->data);   // free the page's data buffer
    pyramidicFree(p);                              // free the page struct
    p = next;                                  // advance to the saved next
  }
}

/* Append one fresh/recycled page as the new write tail, resetting writeOff.
Shared by pyramidicOutputClaim() and pyramidicOutputPagesEnsureCapacity() to
eliminate 4x duplication in IRAM (runs once per page). */
static IRAM_ATTR __attribute__((noinline)) int outputPageAppendFresh(pyramidicStream stream) {
  struct pyramidicOutputPage *page = pyramidicOutputPageNew(stream, stream->numChannels);
  if (page == NULL) return 0;
  page->next = NULL;
  if (stream->outputPageCount == 0) {
    stream->outputPageHead = page;
    stream->outputPageTail = page;
    stream->outputPageCount = 1;
  } else {
    stream->outputPageTail->next = page;
    stream->outputPageTail = page;
    stream->outputPageCount++;
  }
  if (stream->outputPageHigh < stream->outputPageCount) {
    stream->outputPageHigh = stream->outputPageCount;
  }
  stream->outputWriteOff = 0;
  stream->outputBuffer = page->data;
  return 1;
}

/* Claim a contiguous run in the current write page for a pure copy path (unity
passthrough, bulk copy, volume copy). The run is bounded by the current page's
free room; the caller loops for the remainder. Returns NULL when a page cannot be
allocated or no room remains, so the caller stops and resumes after its drain. */
IRAM_ATTR short *pyramidicOutputClaim(pyramidicStream stream, int want, int *roomOut) {
  int room;
  if (want <= 0) {
    if (roomOut != NULL) *roomOut = 0;  // no ask: report zero room
    return NULL;
  }
  if (stream->outputPageCount == 0 ||
      stream->outputWriteOff >= stream->outputPageFrames) {
    if (!outputPageAppendFresh(stream)) {
      if (roomOut != NULL) *roomOut = 0;  // allocation failed: no room
      return NULL;
    }
  }
  room = stream->outputPageFrames - stream->outputWriteOff;  // free room in this page
  if (room > want) room = want;         // never offer more than asked
  if (roomOut != NULL) *roomOut = room; // report the run length
  if (room <= 0) return NULL;           // no room on the fresh page
  return stream->outputBuffer + stream->outputWriteOff * stream->numChannels;  // contiguous run
}

/* Truncate the readable tail to newPending frames (flush accounting). Walks the
queue so page fills and read offsets stay consistent; dropped pages return to the
free list. */
PYRAMIDIC_COLD_SECTION void pyramidicOutputTruncate(pyramidicStream stream, int newPending) {
  if (newPending < 0) newPending = 0;  // clamp to an empty tail
  if (newPending >= stream->numOutputSamples) return;  // nothing to drop
  if (newPending == 0) {  // full truncate: recycle the whole queue
    struct pyramidicOutputPage *p = stream->outputPageHead;
    while (p != NULL) {
      struct pyramidicOutputPage *next = p->next;  // save next before recycling
      pyramidicOutputPageRecycle(stream, p);
      p = next;
    }
    stream->outputPageHead = NULL;  // empty queue
    stream->outputPageTail = NULL;
    stream->outputPageCount = 0;    // no live pages
    stream->outputWriteOff = 0;
    if (stream->outputPageFree != NULL) {
      stream->outputBuffer = stream->outputPageFree->data;  // next write page
    }
    stream->numOutputSamples = 0;
    return;
  }
  {
    int acc = 0;
    struct pyramidicOutputPage *p = stream->outputPageHead;
    while (p != NULL) {  // walk the queue in frame order
      int avail = p->fill - p->readOff;  // readable frames in this page
      if (avail <= 0) {
        p = p->next;
        continue;
      }
      if (newPending <= acc + avail) {  // cut lands inside this page
        int keep = newPending - acc;
        struct pyramidicOutputPage *drop;
        p->fill = p->readOff + keep;  // keep only the prefix
        drop = p->next;
        p->next = NULL;               // new tail ends here
        while (drop != NULL) {
          struct pyramidicOutputPage *next = drop->next;
          pyramidicOutputPageRecycle(stream, drop);
          stream->outputPageCount--;  // dropped page leaves the live count
          drop = next;
        }
        stream->outputPageTail = p;
        stream->outputWriteOff = p->fill;  // next write starts after the kept frames
        stream->outputBuffer = p->data;
        stream->numOutputSamples = newPending;
        return;
      }
      acc += avail;
      p = p->next;
    }
    stream->numOutputSamples = acc;  // asked beyond the tail: keep what exists
  }
}

/* Paged-output room check for one time-stretch emit. An emit never spans pages:
if the current page cannot hold it, a fresh page is taken. The ring grows freely,
so a fresh page always grants room. Keep noinline so page allocation stays out of
the hot handler text. */
IRAM_ATTR int __attribute__((noinline)) pyramidicOutputPagesEnsureCapacity(pyramidicStream stream, int numSamples) {
  if (numSamples <= 0) return 1;  // nothing to place
  if (numSamples > stream->outputPageFrames) {  // emit cannot fit one page
    stream->lastFailCode = PYRAMIDIC_FAIL_GROW_OUT;
    return 0;
  }
  if (stream->outputPageCount == 0 ||
      stream->outputWriteOff + numSamples > stream->outputPageFrames) {
    if (!outputPageAppendFresh(stream)) {
      stream->lastFailCode = PYRAMIDIC_FAIL_GROW_OUT;
      return 0;
    }
  }
  return 1;
}

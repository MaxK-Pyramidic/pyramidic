/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Flush family: finish a stream when the input has ended.

W = stream->maxRequired = 2 * maxPeriod (sampleRate / 65 Hz), rounded up to the
decimation grid; 1476 frames at 48 kHz. One DSP step needs W input frames.

At end of input fewer than W real frames remain, so the DSP would not run and the
tail would be lost. The flush appends silence until it can run.

Trigger: the ADF element's _pyramidic_process() sees feed_eof and
pyramidicInputBacklog() < W, then calls element_flush() once. The API/PC path has no
detector; the caller calls pyramidicFlushStream() after the last write.

The flush appends 2 * W silence frames in chunks, running the normal DSP step
whenever the input ring fills, until the backlog is below W. 2 * W covers the
queued real tail plus the pitch/overlap history. The silence is crossfaded into
the tail (so the output fades out) and makes the DSP produce more output than the
stream owes.

E = pyramidicFlushExpectedSamples(): pending output (produced-but-unread audio in the
output page FIFO, counted by numOutputSamples) plus real remaining input at the
current speed, computed before padding. Pending copy frames queued by a fractional
OLA cycle (remainingInputToCopy, not yet executed at flush entry) are counted 1:1
instead of at the speed ratio: they emit one output frame per input frame, so the
credit term pending * (S - 32768) keeps E exact at fractional speeds. Pending is
used raw with no upper clamp against numInputSamples: when it exceeds the remaining
input, the excess credit restores output already withheld by the last fractional
OLA cycle, and flush padding supplies the matching copy frames. The term is zero
for S <= 0.5x, S = 1.0x, and S >= 2.0x. Both the one-shot and element callers use
the same function. A finished stream delivers E.

Excess = pending output beyond the target: E for the one-shot driver, or E minus
frames already pushed for the element. pyramidicCompactFlushFinish(t) calls
pyramidicOutputTruncate(t), which compares t with numOutputSamples; if pending is
larger it keeps t frames by cutting the page fill at the cut point and recycles
the pages after it. No heap memory is freed.

Entry points: pyramidicFlushExpectedSamples() returns E (read-only);
pyramidicCompactFlushFinish(t) trims to t and resets; pyramidicFlushStream() is the
one-shot driver.

Reset in pyramidicCompactFlushFinish(): input pages recycled, pending input cleared,
fractional residues and phase state zeroed, skip buffers memset, and the pitch
cache invalidated (searchGen bumped, pendingGen/pendingPeriod cleared). Reset,
not freed.

Why the element path is split: it must drain to the ADF sink while the flush is
still producing, and the sink cannot give frames back. It stops pushing at E and
passes the remainder to the finish. The one-shot driver has no live consumer and
trims at the end. Same bytes; the split makes the cap enforceable. */

#include <string.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Expected deliverable frames E: pending output plus the real remaining input at
the current speed, rounded to nearest, with pending copy frames counted 1:1 raw
(pending * (S - 32768) in the numerator, no upper clamp); 0 for a null or
zero-speed stream. */
PYRAMIDIC_COLD_SECTION int pyramidicFlushExpectedSamples(pyramidicStream stream) {
  int S;
  if (stream == NULL || stream->effectiveSpeedQ15 == 0) return 0;
  S = stream->effectiveSpeedQ15;
  /* Rationale: pending copy frames are counted 1:1 in the credit even when
  they exceed the remaining real input: the last fractional OLA cycle already
  withheld pending * (S - 32768) / S output, and the flush padding supplies the
  matching copy frames to recover it. Bound: pending * |S - 32768| <=
  maxPeriod * 65536 (fits int64); credit <= maxPeriod samples. A negative credit
  on the slow-down branch (pre-flush output already exceeds ideal) is clamped by
  the truncate/element guards. */
  int pending = stream->remainingInputToCopy;
  if (pending < 0) pending = 0;
  return stream->numOutputSamples +
      pyramidicDiv64_32_signed(((int64_t)stream->numInputSamples << 15)
          + (int64_t)pending * (S - 32768) + (S >> 1), S);
}

/* Finish a compact flush: truncate pending output to pendingTarget, then clear
all input consumption and pipeline state for reuse (nothing is freed). */
PYRAMIDIC_COLD_SECTION int pyramidicCompactFlushFinish(pyramidicStream stream, int pendingTarget) {
  if (stream == NULL) return 0;
  pyramidicOutputTruncate(stream, pendingTarget);
  stream->numInputSamples = 0;
  pyramidicInputPagesReset(stream);
  stream->timeErrorQ16 = 0;
  /* Flush epoch reset: pyramidicFlushStream() and the element finish both end at
  pyramidicCompactFlushFinish(); reset all shared pipeline residues and ring state. */
  pyramidicResetPipelineState(stream);
  if (stream->skip3Buf != NULL) {
    memset(stream->skip3Buf, 0, (2 * stream->skip3BufSize + 8) * sizeof(int16_t));
  }
  if (stream->skipNBuf != NULL) {
    memset(stream->skipNBuf, 0, (2 * stream->skipNBufSize + 2 * stream->gridSnapSkip) * sizeof(int16_t));
  }
  stream->searchGen++;
  stream->pendingGen = 0;
  stream->pendingPeriod = 0;
  return 1;
}

/* One-shot flush driver. Pads 2W silent frames through the DSP, truncates to
the expected deliverable count, and resets the stream. */
PYRAMIDIC_COLD_SECTION int pyramidicFlushStream(pyramidicStream stream) {
  /* Rationale: free-first setter failure leaves the stream invalid; a flush has
  nothing to drain until the caller destroys and recreates the stream. */
  if (stream == NULL) return 0;
  if (stream->outputBuffer == NULL) {
    stream->lastFailCode = PYRAMIDIC_FAIL_NULL_BUFS;
    return 0;
  }
  int maxRequired = stream->maxRequired;
  int expected = pyramidicFlushExpectedSamples(stream);

  /* Append silence to push the remaining input through the pipeline. The input
  ring capacity is frozen at create, so this call is the feed-path check, not a
  growth; process whenever the ring is near full. Rationale: one-pass pull flush —
  the flush feeds, processes, and then truncates to E. */
  if (!pyramidicEnlargeInputBufferIfNeeded(stream, 2 * maxRequired)) {
    return 0;
  }
  /* Rationale: feed the silence through the page ring from a small stack zero
  block; there is no W scratch to reuse. When the page ring fills during the
  silence feed, process to free up pages. */
  {
    int savedCap = stream->outputBudget;
    short zeros[128 * 2];
    const int zeroFrames = 128;  // 512 B stack block at stereo; bounds each feed step
    stream->outputBudget = 0;
    memset(zeros, 0, sizeof(zeros));
    for (int left = 2 * maxRequired; left > 0; ) {
      int n = (left < zeroFrames) ? left : zeroFrames;
      int room = stream->inputBufferSize - stream->numInputSamples;
      if (room < n) {
        if (!pyramidicProcessStream(stream)) {
          stream->outputBudget = savedCap;
          return 0;
        }
      }
      if (!pyramidicFeedShortToStream(stream, zeros, n)) {
        stream->outputBudget = savedCap;
        return 0;
      }
      left -= n;
    }
    int guard = 0;
    /* Conservative anti-hang bound (normal drain finishes in ~2 passes once
    2W is padded in W-sized chunks). */
    while (stream->numInputSamples >= maxRequired && guard++ < 4096) {
      if (!pyramidicProcessStream(stream)) {
        stream->outputBudget = savedCap;
        return 0;
      }
    }
    stream->outputBudget = savedCap;
  }
  /* Truncate the extra output the silence padding produced, then reset all
  pipeline state for next use. */
  return pyramidicCompactFlushFinish(stream, expected);
}

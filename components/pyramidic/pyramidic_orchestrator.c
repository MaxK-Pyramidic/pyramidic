/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic unified per-frame PSOLA orchestrator (mono and stereo):
pyramidicChangeSpeed(), speed-up/slowdown/bulk-copy handlers, and copy/passthrough
output helpers. Note: the top-level API entry wrapper pyramidicProcessStreamInput()
lives in pyramidic_entry.c; channel-specialized Hanning OLA crossfade kernels live in
pyramidic_ola.c; pitch search lives in pyramidic_pitch*.c; low-rate decimation ring
fills live in pyramidic_decimate.c. */

#include <string.h>
#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Matches hanning_lut_256[257] (256 points + [256] guard); drives Q16 phase
increment ((HANNING_LUT_SIZE << 16) / newSamples) for pyramidicHanningWeight(). */
#ifndef HANNING_LUT_SIZE
#define HANNING_LUT_SIZE 256
#endif

/* Cold-split non-unity copy scaling: Q15 API volume converted once to Q12
(4096 = 1.0x; 16x cap = 65536). Shared by stereo and mono copy paths. */
static PYRAMIDIC_COLD_SECTION void copyToOutputScaled(
    short *out, const short *samples, int count, int vol) {
  int vol12 = (vol + 4) >> 3;
  if (vol12 > 65536) vol12 = 65536;
  while (count--) {
    int value = (*samples++ * vol12 + 2048) >> 12;
    if (value > 32767) value = 32767;
    else if (value < -32768) value = -32768;
    *out++ = value;
  }
}

/* Pure copy dispatcher over input/output page runs (mono and stereo). Unity
volume uses memcpy; non-unity delegates to cold copyToOutputScaled(). A partial
return means the pull output budget/page cap was reached.
Tradeoff: shared noinline helper between handleBulkCopy() and
pyramidicCopyInputToOutput() saves ~200-250 B IRAM at a ~6-cycle call cost per bulk copy
(1.0-2.0x / 0.5-1.0x) and per unity-speed (1.0x) pass; zero impact at >= 2.0x
or <= 0.5x. */
static IRAM_ATTR int __attribute__((noinline)) copyPageToOutput(
    pyramidicStream stream, int srcOffset, int numSamples) {
  int cap = stream->outputBudget;
  int want = numSamples;
  int done = 0;
  int channels = stream->numChannels;
  pyramidicInputRun in;
  if (cap > 0 && want > cap) want = cap;
  pyramidicInputPagesSeek(stream, srcOffset, &in);
  while (done < want) {
    int room = 0;
    int left;
    short *dst;
    short *out = pyramidicOutputClaim(stream, want - done, &room);
    if (out == NULL || room <= 0) break;
    left = room;
    dst = out;
    while (left > 0) {
      int n = 0;
      const short *p = pyramidicInputPagesPeek(&in, &n);
      if (n > left) n = left;
      if (n <= 0) break;
      if (stream->volume == 32768) {
        memcpy(dst, p, (size_t)n * channels * sizeof(short));
      } else {
        copyToOutputScaled(dst, p, n * channels, stream->volume);
      }
      dst += n * channels;
      left -= n;
      pyramidicInputPagesAdvance(&in, n);
    }
    if (left > 0) break;  // defensive: ring underrun must not commit short data
    pyramidicOutputCommit(stream, room);
    done += room;
  }
  return done;
}

/* Bulk copy from input to output. Delegates paged copy and scaling to
copyPageToOutput(), preserving compactMode output cap. Marked noinline to keep
pyramidicProcessStreamInput() compact under aggressive inlining. */
IRAM_ATTR int __attribute__((noinline)) pyramidicCopyInputToOutput(pyramidicStream stream, int numSamples) {
  int cap = stream->outputBudget;
  int chunk = numSamples;
  int done;
  if (cap > 0 && chunk > cap) chunk = cap;
  if (cap > 0 && stream->compactMode) {
    int freeOut = cap - stream->numOutputSamples;
    if (freeOut < 0) freeOut = 0;
    if (chunk > freeOut) chunk = freeOut;
  }
  done = copyPageToOutput(stream, 0, chunk);
  pyramidicRemoveInputSamples(stream, done);
  return 1;
}

/* Copy leftover input samples from a fractional-speed bulk copy to the output. */
static IRAM_ATTR int __attribute__((noinline)) handleBulkCopy(pyramidicStream stream, int position) {
  int toCopy = stream->remainingInputToCopy;
  int numSamples = stream->numInputSamples;
  int copied;
  if (toCopy > numSamples - position) toCopy = numSamples - position;
  copied = copyPageToOutput(stream, position, toCopy);
  stream->remainingInputToCopy -= copied;
  return copied;
}

/* Cold extreme-speed fallback: triggers when desiredN < C/2 (above ~19.3x at
44.1 kHz / ~21.0x at 48 kHz for 400 Hz pitches; up to ~114x/124x for 65 Hz).
Clears incremental pyramid validity and runs gs-snapped Phase B crossfade. */
static PYRAMIDIC_COLD_SECTION int handleSpeedUpExtremeFallback(
    pyramidicStream stream, int desiredN) {
  int gs = stream->gridSnapSkip;
  int snappedNew;
  stream->pyrIncrValid = 0;
  if (gs == 1) {
    snappedNew = desiredN;
  } else {
    snappedNew = gs * (int)((uint64_t)(uint32_t)desiredN * stream->gridSnapInvMagic >> 32);
    stream->gridSnapResidueQ0 += (desiredN - snappedNew);
    if (stream->gridSnapResidueQ0 >= gs) {
      snappedNew += gs;
      stream->gridSnapResidueQ0 -= gs;
    }
  }
  return snappedNew;
}

/* Unified speed-up handler (mono and stereo): exact Q16 skip ratio + A-first
grid advance for >=2.0x; floor-rounded grid advance + sigma-delta bulk copy
for fractional 1.0-2.0x; dispatches to channel-specific 5-arg OLA kernel. */
static IRAM_ATTR int __attribute__((noinline)) handleSpeedUp(pyramidicStream stream, int position, int period) {
  int S = stream->effectiveSpeedQ15;
  int numChannels = stream->numChannels;
  int isPyr = PYRAMIDIC_IS_PYRAMID_RATE(stream->sampleRate);
  int grid = isPyr ? pyramidicCoarseSkip(stream->sampleRate) : stream->gridSnapSkip;
  int newSamples, advance;

  stream->advanceIsExact = 0;

  /* Phase A: Parameter Derivation */
  if (__builtin_expect(PYRAMIDIC_IS_GE2X_HANDLING(S), 1)) {
    /* Exact >=2x emitted length (two-level sigma-delta timing correction, no
    float or per-frame divide): skipFractionQ16 carries the sub-sample fraction
    left after desiredN = prod >> 16; skipCompAcc carries the exact remainder
    lost when pyramidicUpdateRatioCache() floored skipRatioQ16 (up to ~0.4% drift in Q8).
    When comp reaches skipCompThreshold (den << 16), one whole sample (65536 Q16
    units) is injected into prod so N and A = P + N stay sample-continuous.
    P < 65536 guarantees at most one kick per frame (at 2.0x, remainder is 0). */
    uint64_t prod = (uint64_t)(uint32_t)period * stream->skipRatioQ16
                  + stream->skipFractionQ16;
    uint64_t comp = (uint64_t)(uint32_t)period * stream->skipRatioRem
                  + stream->skipCompAcc;
    if (stream->skipCompThreshold != 0 && comp >= stream->skipCompThreshold) {
      comp -= stream->skipCompThreshold;
      prod += 65536;  // 65536 Q16 units = one emitted sample.
    }
    stream->skipCompAcc = comp;
    int desiredN = (int)(prod >> 16);
    stream->skipFractionQ16 = (uint32_t)(prod & 0xFFFFu);

    /* A-first: grid-aligned advance A is primary; crossfade realN = A - P is
    derived from it so OLA geometry and step agree by construction (avoiding
    the ±2-sample wobble from snapping N after the fact). */
    int raw = period + desiredN + stream->gridAdvanceResidue;
    int A = (isPyr && __builtin_expect(grid == 12, 1))
        ? ((raw + 6) / 12) * 12
        : afSnapAdvance(raw, grid);
    int realN = A - period;
    if (__builtin_expect(realN > 0, 1)) {
      stream->gridAdvanceResidue = raw - A;
      stream->advanceIsExact = 1;
      newSamples = realN;
      advance = A;
    } else {
      /* Extreme speed (grid snap leaves A <= P): fall back to snapped N and
      leave gridAdvanceResidue unchanged; caller regulates advance. */
      newSamples = handleSpeedUpExtremeFallback(stream, desiredN);
      advance = period + newSamples;
    }
  } else {
    /* Fractional 1.0-2.0x: floor-round advance A onto grid so the search ring
    stays grid-aligned; N = A - P aligns copy start with crossfade end; copy
    length C absorbs the floor remainder via sigma-delta on copyGridResidueQ16
    (bounded < grid * 65536 Q16) so copy end stays grid-aligned too. The Q16
    copy product is exact on average: period * remSkipRatioRem feeds
    remSkipCompAcc and kicks one extra sample (65536 Q16 units) each time the
    accumulated remainder reaches remSkipCompThreshold (the denominator scaled
    by 2^16); period <= maxPeriod <= 7692 < 65536 bounds the kick to at most
    one per frame. This replaces the Q8 ratio floor that biased 1.99x by
    -1133 ppm. Nested floor((acc >> 16) / grid) keeps the divide 32-bit;
    uint64/int64 prevent product and sum overflow. */
    int A = (2 * period / grid) * grid;
    int N = A - period;
    if (__builtin_expect(N <= 0, 0)) {
      A = 2 * period;
      N = period;
      if (isPyr) stream->pyrIncrValid = 0;
    }
    uint64_t prod = (uint64_t)(uint32_t)period * stream->remSkipRatioQ16;
    uint64_t comp = (uint64_t)(uint32_t)period * stream->remSkipRatioRem
                  + stream->remSkipCompAcc;
    if (stream->remSkipCompThreshold != 0 && comp >= stream->remSkipCompThreshold) {
      comp -= stream->remSkipCompThreshold;
      prod += 65536;  /* one sample in Q16 units */
    }
    stream->remSkipCompAcc = comp;
    int64_t acc = (int64_t)stream->copyGridResidueQ16 + (int64_t)prod
                + ((int64_t)(2 * period - A) << 16);
    if (acc < 0) acc = 0;
    int32_t q = (int32_t)(acc >> 16) / (int32_t)grid;
    int C = (int)(q * grid);
    if (C < 0) C = 0;  /* C = 0 near 2.0x is valid, not a stall. */
    acc -= (int64_t)C << 16;
    stream->copyGridResidueQ16 = (int32_t)acc;

    newSamples = N;
    advance = A;
    stream->advanceIsExact = 1;
    stream->grid3AdvanceResidue = 0;
    stream->remainingInputToCopy = C;
  }

  /* Phase B2: zero-length guard (prevents divide by zero in step_inc). */
  if (__builtin_expect(newSamples == 0, 0)) {
    advance = period;
    stream->advanceIsExact = 0;
    if (advance > stream->monoFilledCount) advance = stream->monoFilledCount;
    return advance;
  }

  /* Phase C: Whole-frame Hanning OLA crossfade, single emit. */
  {
    uint32_t step_inc = ((uint32_t)HANNING_LUT_SIZE << 16) / newSamples;
    int chunk = newSamples;
    if (!pyramidicOutputPagesEnsureCapacity(stream, chunk)) return 0;
    if (__builtin_expect(numChannels == 2, 1)) {
      pyramidicOverlapAddStereoPages(stream, position, position + period, chunk, step_inc);
    } else {
      pyramidicOverlapAddMonoPages(stream, position, position + period, chunk, step_inc);
    }
    pyramidicOutputCommit(stream, chunk);
  }

  if (!stream->advanceIsExact && advance > stream->monoFilledCount) advance = stream->monoFilledCount;
  return advance;
}

/* Cold outline of the slowdown zero-guard body (newSamples == 0). */
static PYRAMIDIC_COLD_SECTION int handleSlowDownZeroInsert(
    pyramidicStream stream, int position, int period, int numChannels) {
  int chunk = period;
  if (!pyramidicOutputPagesEnsureCapacity(stream, chunk)) return 0;
  {
    short *out0 = stream->outputBuffer + stream->outputWriteOff * numChannels;
    pyramidicInputPagesCopyTo(stream, position, out0, chunk);
    pyramidicOutputCommit(stream, chunk);
  }
  return period;
}

/* Unified slowdown handler (mono and stereo): exact insert for <=0.5x; period
copy + period OLA + sigma-delta bulk copy for 0.5-1.0x. */
static IRAM_ATTR int __attribute__((noinline)) handleSlowDown(pyramidicStream stream, int position, int period) {
  int S = stream->effectiveSpeedQ15;
  int numChannels = stream->numChannels;
  int newSamples, advance;

  stream->advanceIsExact = 1;

  if (S <= 16384) {
    /* <=0.5x exact insert (see Sigma-Delta Phase & Grid Residue Accumulators in
    pyramidic_internal.h). Rationale: int32_t narrowing — at 500 kHz
    maxPeriod = 7692, insertNum <= 7692*16384 + 32768 ~= 126M < INT_MAX. */
    int32_t insertNum = (int32_t)((int64_t)period * S + stream->slowInsertResidue);
    int insertDen = 32768 - S;  // U - S in Q15 (always >= 16384 here).
    newSamples = insertNum / insertDen;  // Synthesized OLA insert length.
    stream->slowInsertResidue = insertNum % insertDen;  // Carry sub-sample remainder.
    advance = newSamples;  // Input step matches inserted length (slows progression).
  } else {
    /* Fractional 0.5-1.0x: emit a full 0.5x insert (newSamples = period) and
    interleave unmodified frames at the Q16 copy ratio (see Sigma-Delta Phase
    & Grid Residue Accumulators in pyramidic_internal.h). period *
    remInsertRatioQ16 yields whole copies in the high 16 bits; the low 16 bits
    carry in outputPhaseErrorQ16 (true Q16, 0..65535), and period *
    remInsertRatioRem feeds remInsertCompAcc with a one-sample kick at
    remInsertCompThreshold, so the emitted copy count is exact on average
    (replaces the Q8 ratio floor that biased 0.7x by +185 ppm). period <=
    maxPeriod <= 7692 < 65536 bounds the kick to at most one per frame. */
    newSamples = period;  /* Fixed 0.5x insert length (one full period). */
    uint64_t prod = (uint64_t)(uint32_t)period * stream->remInsertRatioQ16
                  + (uint32_t)stream->outputPhaseErrorQ16;
    uint64_t comp = (uint64_t)(uint32_t)period * stream->remInsertRatioRem
                  + stream->remInsertCompAcc;
    if (stream->remInsertCompThreshold != 0 && comp >= stream->remInsertCompThreshold) {
      comp -= stream->remInsertCompThreshold;
      prod += 65536;  /* one sample in Q16 units */
    }
    stream->remInsertCompAcc = comp;
    int copyCount = (int)(prod >> 16);
    stream->outputPhaseErrorQ16 = (int32_t)(uint32_t)(prod & 0xFFFFu);
    stream->remainingInputToCopy = copyCount;  // Queued for handleBulkCopy() next iter.
    advance = period;  // Step past the period copied into the OLA pair.
  }

  if (__builtin_expect(newSamples == 0, 0)) {
    return handleSlowDownZeroInsert(stream, position, period, numChannels);
  }

  {
    int chunk = period;
    if (!pyramidicOutputPagesEnsureCapacity(stream, chunk)) return 0;
    {
      short *out = stream->outputBuffer + stream->outputWriteOff * numChannels;
      pyramidicInputPagesCopyTo(stream, position, out, chunk);  // Step 1: emit raw period.
      pyramidicOutputCommit(stream, chunk);
    }
    uint32_t step_inc = ((uint32_t)HANNING_LUT_SIZE << 16) / newSamples;
    chunk = newSamples;
    if (!pyramidicOutputPagesEnsureCapacity(stream, chunk)) return 0;
    if (__builtin_expect(numChannels == 2, 1)) {
      /* Step 2: emit crossfade insert. */
      pyramidicOverlapAddStereoPages(stream, position + period, position, chunk, step_inc);
    } else {
      pyramidicOverlapAddMonoPages(stream, position + period, position, chunk, step_inc);
    }
    pyramidicOutputCommit(stream, chunk);
  }

  return advance;
}

/* Rationale: cold helper isolating slow/fast transition resets from the
pyramidicChangeSpeed() prologue. */
static PYRAMIDIC_COLD_SECTION void resetSlowFastState(pyramidicStream stream, int slow) {
  pyramidicResetPipelineState(stream);
  stream->slowSearchActive = slow;
}

/* Rationale: cold helper isolating extreme-speed fallback grid regulation and
remainder division. */
static PYRAMIDIC_COLD_SECTION int regulateFallbackAdvance(pyramidicStream stream, int advance) {
  int grid = stream->gridSnapSkip;
  int rawAdvance = advance + stream->grid3AdvanceResidue;
  int regulated = rawAdvance - (rawAdvance % grid);
  if (regulated < grid) regulated = grid;
  stream->grid3AdvanceResidue = (int8_t)(rawAdvance - regulated);
  return regulated;
}

/* Rationale: cold helper isolating compact frame deferral check away from hot
OLA registers. */
static PYRAMIDIC_COLD_SECTION int tryDeferCompactFrame(pyramidicStream stream, int period) {
  int frameOut = pyramidicCompactFrameBound(stream, period);
  int loopCap = stream->outputBudget;
  if (stream->numOutputSamples + frameOut > loopCap && frameOut <= loopCap) {
    stream->pendingPeriod = period;
    stream->pendingGen = stream->searchGen;
    return 1;
  }
  return 0;
}

/* pyramidicChangeSpeed — main per-frame PSOLA orchestrator, called by
pyramidicProcessStreamInput() in pyramidic_entry.c for all non-unity speeds.
Replaces the former frame-by-frame timeError drip-feed with integer bulk copies
(sigma-delta count from handleSpeedUp / handleSlowDown), Hanning OLA
crossfades, and virtual-head circular search rings (avoiding memmove). Each
iteration processes one maxRequired search window. */
IRAM_ATTR int __attribute__((noinline)) pyramidicChangeSpeed(pyramidicStream stream) {
  int position = 0;
  int numSamples = stream->numInputSamples;
  int maxRequired = stream->maxRequired;
  int S = stream->effectiveSpeedQ15;
  int slow = (S < 32768);
  int isCompact = (stream->outputBudget > 0 && stream->compactMode);
  int isPyr = PYRAMIDIC_USES_PYRAMID_SEARCH(stream);

  /* Slowdown re-decimates each frame locally from head 0 (no cross-frame ring
  phase or grid-snapped advance). On any slow/fast flip, reset ring state and
  residues so the next frame never reuses stale state from the other mode. */
  if (__builtin_expect(slow != stream->slowSearchActive, 0)) {
    resetSlowFastState(stream, slow);
  }

  while (position + maxRequired <= numSamples) {
    stream->advanceIsExact = 0;
    if (__builtin_expect(stream->remainingInputToCopy > 0, 0)) {
      if (__builtin_expect(isCompact, 0)) {
        /* Frame-atomic defer: no partial bulk copy; narrow caps still proceed. */
        int loopCap = stream->outputBudget;
        int bulk = stream->remainingInputToCopy;
        int avail = numSamples - position;
        if (bulk > avail) bulk = avail;
        if (stream->numOutputSamples + bulk > loopCap && bulk <= loopCap) break;
      }
      int copied = handleBulkCopy(stream, position);
      position += copied;
      stream->monoFilledCount = 0;  // Copied samples are not grid-aligned; invalidate.
      if (slow) stream->circularHead = 0;
      if (copied <= 0) break;  // Page cap reached; resume after caller drains.
    } else {
      if (__builtin_expect(slow, 0)) {
        if (__builtin_expect(!isPyr, 0)) {
          pyramidicFillDoubleCircularSkipN(stream, position, 0, maxRequired, 0);
        }
        stream->circularHead = 0;
        stream->monoFilledCount = 0;
      } else {
        /* Fill skipN on non-pyramid bands; keep monoFilledCount updated on all
        bands so extreme-speed fallback (desiredN < C/2) clamps stay exact. */
        int fillCount = maxRequired - stream->monoFilledCount;
        if (__builtin_expect(fillCount > 0, 0)) {
          if (__builtin_expect(!isPyr, 0)) {
            pyramidicFillDoubleCircularSkipN(stream, position, stream->monoFilledCount,
                                    fillCount, stream->circularHead);
          }
          stream->monoFilledCount = maxRequired;
        }
      }

      int period;
      if (__builtin_expect(isCompact && position == 0 &&  // Reuse deferred pitch if unchanged.
          stream->pendingGen == stream->searchGen &&
          stream->pendingPeriod >= stream->minPeriod &&
          stream->pendingPeriod <= stream->maxPeriod, 0)) {
        period = stream->pendingPeriod;
      } else {
        period = pyramidicFindPitchPeriod(stream, position, 1);
      }
      if (__builtin_expect(isCompact, 0)) {
        if (tryDeferCompactFrame(stream, period)) break;
      }
      int advance;
      if (S > 32768) {
        advance = handleSpeedUp(stream, position, period);
      } else {
        advance = handleSlowDown(stream, position, period);
      }
      if (__builtin_expect(advance <= 0, 0)) return 0;
      /* Fallback-only advance regulation (retained solely for extreme speed
      where A-first grid snap left A <= period). */
      if (__builtin_expect(!stream->advanceIsExact, 0)) {
        advance = regulateFallbackAdvance(stream, advance);
      }
      position += advance;

      /* Reuse remaining ring data when advance < monoFilledCount; else reset. */
      if (__builtin_expect(slow, 0)) {
        stream->monoFilledCount = 0;
        stream->circularHead = 0;
        stream->grid3AdvanceResidue = 0;
      } else if (advance < stream->monoFilledCount) {
        stream->circularHead += advance;
        if (stream->circularHead >= maxRequired) {
          stream->circularHead -= maxRequired;
        }
        stream->monoFilledCount -= advance;
      } else {
        stream->monoFilledCount = 0;
        stream->circularHead = 0;
        stream->grid3AdvanceResidue = 0;
      }
      if (__builtin_expect(isCompact, 0)) stream->pendingGen = 0;
    }

    if (__builtin_expect(stream->outputBudget > 0 &&
        stream->numOutputSamples >= stream->outputBudget, 0)) {
      break;
    }
  }
  pyramidicRemoveInputSamples(stream, position);
  return 1;
}

/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core — pitch engine: entry, dispatcher, and shared coarse helpers. */

#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"
#include "pyramidic_pitch_internal.h"

/* Coarse L0 AMDF comparison helper with a 32-bit fast path. The AMDF sum is at
most maxPeriod×65535; after >>5 each cross-product is at most 2048×maxPeriod².
The maxPeriod ≤ 1024 guard caps both at 2^31, safe in 32-bit unsigned; above it
(e.g. 96 kHz, maxPeriod 1476, ≈4.46B) the uint64 form keeps exactness.
always_inline: zero call overhead; single call site below. */
static inline __attribute__((always_inline)) int coarseWins(unsigned long diff5, int period,
    unsigned long minDiff5, int bestPeriod, int maxPeriod)
{
    if (__builtin_expect(maxPeriod <= 1024, 1))
        return diff5 * (unsigned long)bestPeriod < minDiff5 * (unsigned long)period;
    return (uint64_t)diff5 * bestPeriod < (uint64_t)minDiff5 * period;
}

/* AMDF pitch search on mono samples. Used by the fine-only, low-rate ladder,
and generic paths; the normal pyramid path has its own kernels. Stride-4
unrolled inner loop for throughput. Returns best period and scaled min diff.
worstPeriod/maxDiff5 tracking evicted: the callers discard the max-side
out-value, so the per-candidate 64-bit cross-mult is pure waste. Only
best-comparator and minDiff5 retained. */
PYRAMIDIC_COLD_SECTION int pyramidicFindPitchPeriodInRangeMono(short* samples, int minPeriod, int maxPeriod,
                                     int* retMinDiff5) {
  int period, bestPeriod = 0;
  short* s;
  short* p;
  unsigned long diff, diff5, minDiff5 = 0;
  int i;

  for (period = minPeriod; period <= maxPeriod; period++) {
    diff = 0;
    int period1 = period;
    s = samples;
    p = samples + period;
    i = 0;

    {
      short *sp = samples, *pp = samples + period;
      int n = (int)(period1) >> 2;
      short s_t, p_t;
      while (n--) {
        s_t = sp[0]; p_t = pp[0]; diff += __builtin_abs(s_t - p_t);
        s_t = sp[1]; p_t = pp[1]; diff += __builtin_abs(s_t - p_t);
        s_t = sp[2]; p_t = pp[2]; diff += __builtin_abs(s_t - p_t);
        s_t = sp[3]; p_t = pp[3]; diff += __builtin_abs(s_t - p_t);
        sp += 4; pp += 4;
      }
      i = (int)(sp - samples);
    }
    for (; i < period; i++) {
      diff += __builtin_abs(s[i] - p[i]);
    }
    /* >>5 keeps the cross-product inside the 32-bit path at maxPeriod ≤ 1024;
    higher maxPeriod takes the 64-bit form (see coarseWins). */
    diff5 = diff >> 5;
    if (bestPeriod == 0 || coarseWins(diff5, period, minDiff5, bestPeriod, maxPeriod)) {
      minDiff5 = diff5;
      bestPeriod = period;
    }
  }
  *retMinDiff5 = (int)minDiff5;
  return bestPeriod;
}

/* pyramidicFindPitchPeriod — pitch period dispatcher. Picks unified PYRAMID
(>=22.05 kHz), fine-only (<8 kHz), or low-rate ladder (8-<22.05 kHz) via the
shared band predicate. The search that runs always matches the buffer that was
filled. Pinned to IRAM (+66 B) to eliminate a per-period IRAM->Flash->IRAM
round-trip. */
IRAM_ATTR int __attribute__((noinline)) pyramidicFindPitchPeriod(pyramidicStream stream, int frameOffset, int preferNewPeriod) {
  (void)preferNewPeriod;
  int p;
  int band = pyramidicSearchBand(stream->sampleRate);
  /* Both mono and stereo at unified PYRAMID rates (>=22.05 kHz) take this path —
  coarse/L1/L2 kernels are channel-agnostic (operate on bC/s3 scalars); fine
  dispatches mono/stereo inside pyramidicRefineSkip3Winner(). */
  if (__builtin_expect(band == PYRAMIDIC_SEARCH_PYRAMID, 1)) {
    int minP = stream->minPeriod, maxP = stream->maxPeriod, maxR = stream->maxRequired;
    p = pyramidicFindPitchPeriodPyramid(stream, frameOffset, minP, maxP, maxR);
  } else if (__builtin_expect(band == PYRAMIDIC_SEARCH_FINE_ONLY, 0)) {
    p = pyramidicFindPitchPeriodFineOnly(stream);
  } else {
    p = pyramidicFindPitchPeriodStereoGeneric(stream, frameOffset);
  }
  return p;
}

/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core — pitch engine: generic and low-rate search paths. */

#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"
#include "pyramidic_pitch_internal.h"

/* Fine-only rung (<8 kHz): full-rate, full-range search on the gs=1 skipN buffer.
Rationale: below 8 kHz the upstream-shaped search is a single-level skip=1 AMDF. The skipN
buffer is already a mono downmix at the same rate (gs=1), so it is the full-rate signal;
there is no middle stage and no ±2 refinement to reach. Cold-outlined because it never
runs on >=22.05 kHz unified PYRAMID rates. */
PYRAMIDIC_COLD_SECTION int pyramidicFindPitchPeriodFineOnly(pyramidicStream stream) {
  /* gs is always 1 on FINE_ONLY (<8 kHz), so no circularHead / gs divide. */
  int16_t* skipN = stream->skipNBuf + stream->circularHead;
  int minDiff;
  return pyramidicFindPitchPeriodInRangeMono(skipN, stream->minPeriod, stream->maxPeriod, &minDiff);
}

/* Low-rate ladder pitch search (8-<22.05 kHz): /N AMDF on skipN -> band-chosen
middle -> shared ±2 fine. PYR2 (8-<12 kHz) has only the /2 coarse whose winner
x2 is the fine centre; PYR3 (/3, 12-<16 kHz) and PYR4 (/4, 16-<22.05 kHz) add
one lazy /2 search around the xN anchor. All >=22.05 kHz rates use the unified
PYRAMID engine in pyramidic_pitch_pyramid.c. */
PYRAMIDIC_COLD_SECTION int pyramidicFindPitchPeriodStereoGeneric(pyramidicStream stream, int frameOffset) {
  int minPeriod = stream->minPeriod;
  int maxPeriod = stream->maxPeriod;
  int pitchSkip = stream->pitchSkip;
  int band = pyramidicSearchBand(stream->sampleRate);
  int retPeriod;

  /* Coarse L0: AMDF on skipN, whose entries are gs (2, 3, or 4) input samples
  each (FINE_ONLY gs=1 routes to pyramidicFindPitchPeriodFineOnly()). Bounds and head
  convert to skipN indices via gridSnapInvMagic without hardware divides. */
  int gs = stream->gridSnapSkip;
  uint32_t inv = stream->gridSnapInvMagic;
  int headIdx = (int)((uint64_t)(uint32_t)stream->circularHead * inv >> 32);
  int16_t* skipN = stream->skipNBuf + headIdx;
  int coarseMinP = (int)((uint64_t)(uint32_t)minPeriod * inv >> 32);
  int coarseMaxP = (int)((uint64_t)(uint32_t)maxPeriod * inv >> 32);
  int coarseMinDiff;
  int coarseP = pyramidicFindPitchPeriodInRangeMono(skipN, coarseMinP, coarseMaxP, &coarseMinDiff);

  /* Convert skipN index back to full-resolution period (stride gs — see above). */
  int anchorP = coarseP * gs;

  int p2;
  if (band == PYRAMIDIC_SEARCH_PYR2) {
    p2 = anchorP;
  } else {
    /* PYR3/PYR4 middle: one lazy /2 re-search around the ×N anchor. Periods are
    halved here (±2N half-rate = ±4N full-rate), matching the upstream L1's ±4·skip
    refinement, so the seed handed to the ±2 fine comes from a window no narrower
    than upstream. */
    int halfMin = (minPeriod + 1) >> 1;
    int halfMax = maxPeriod >> 1;
    int p2Min = (anchorP - 4 * pitchSkip) >> 1;
    int p2Max = (anchorP + 4 * pitchSkip) >> 1;
    if (p2Min < halfMin) p2Min = halfMin;
    if (p2Max > halfMax) p2Max = halfMax;
    if (p2Max < p2Min) p2Max = p2Min;

    int fillLen = 2 * p2Max;
    int16_t* s2 = stream->skip3Buf;
    /* Rationale: lazy decimation — only the 2*p2Max entries this search needs are
    built. An entry is one decimated buffer sample and consumes stride input frames
    (2 here); 2*p2Max covers two periods for the AMDF lag. The paged input ring is
    read run-by-run instead of decimating the whole window. */
    pyramidicInputRun srcRun;
    int i = 0;
    pyramidicInputPagesSeek(stream, frameOffset, &srcRun);
    while (i < fillLen) {
      int n = 0;
      const short* src = pyramidicInputPagesPeek(&srcRun, &n);
      int groups = n / 2;
      if (groups > fillLen - i) groups = fillLen - i;
      if (groups > 0) {
        if (stream->numChannels == 1) {
          /* Loop: lazy /2 decimate mono samples → skip3 scratch */
          for (int j = 0; j < groups; j++) {
            s2[i++] = (int16_t)((src[0] + src[1]) >> 1);
            src += 2;
          }
        } else {
          /* Loop: lazy /2 decimate stereo frames → skip3 scratch */
          for (int j = 0; j < groups; j++) {
            s2[i++] = (int16_t)(((src[0] + src[1]) + (src[2] + src[3])) >> 2);
            src += 4;
          }
        }
        pyramidicInputPagesAdvance(&srcRun, groups * 2);
        continue;
      }
      if (n <= 0) break;
      /* Rationale: a 2-frame group that straddles a page boundary cannot be read as a
      contiguous pair; pyramidicInputPagesReadRun copies it across the page runs (zero-filling
      on ring underrun). Units stay in frames: each entry consumes 2 frames, and the
      advance is 2*groups frames — mixing frames with entries over-reads the page allocation. */
      {
        short group[2 * 2];
        pyramidicInputPagesReadRun(&srcRun, group, 2);
        if (stream->numChannels == 1) {
          s2[i++] = (int16_t)((group[0] + group[1]) >> 1);
        } else {
          s2[i++] = (int16_t)(((group[0] + group[1]) + (group[2] + group[3])) >> 2);
        }
      }
    }

    int p2Diff;
    int bestP2 = pyramidicFindPitchPeriodInRangeMono(s2, p2Min, p2Max, &p2Diff);
    p2 = bestP2 * 2;  // Convert half-rate period back to full-rate domain.
  }

  /* Fine: same ±2 directional kernel as the pyramid path, via the mono/stereo dispatcher. */
  unsigned long finalDiff;
  int finalP = pyramidicRefineSkip3Winner(stream, frameOffset, p2, minPeriod, maxPeriod, &finalDiff);

  (void)finalDiff;
  retPeriod = finalP;

  return retPeriod;
}

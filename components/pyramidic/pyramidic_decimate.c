/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic low-rate (<22.05 kHz) decimation ring fill.
Unified PYRAMID (>=22.05 kHz) reads its eager bC/s3 rings directly, so this
entire TU serves only FINE_ONLY / PYR2 / PYR3 / PYR4 and lives in
PYRAMIDIC_COLD_SECTION (evicting ~460-490 B from hot
.flash.text). */

#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Sum one group of `skip` audio frames across contiguous page runs (unified
mono and stereo). On <22.05 kHz (skip <= 4), max |sum| <= 4*2*32768 = 262,144
<< INT32_MAX, so flat int32_t accumulation over `n * channels` shorts is 100%
bit-exact associative for both ch==1 and ch==2. */
static PYRAMIDIC_COLD_SECTION int32_t inputGroupSum(pyramidicInputRun *run, int skip) {
  int32_t groupSum = 0;
  int left = skip;
  int channels = run->channels;
  while (left > 0) {
    int n = 0;
    const short *p = pyramidicInputPagesPeek(run, &n);
    if (n <= 0) break;  // defensive: ring underrun must not spin
    if (n > left) n = left;
    int m = n * channels;
    for (int i = 0; i < m; i++) {
      groupSum += p[i];
    }
    pyramidicInputPagesAdvance(run, n);
    left -= n;
  }
  return groupSum;
}

/* Fill the double-circular skipN buffer from paged input (5 register-passed
args). Right-shift is constant >> 5 because this path serves only <22.05 kHz
bands where skip = gridSnapSkip <= 4. */
PYRAMIDIC_COLD_SECTION void pyramidicFillDoubleCircularSkipN(
    pyramidicStream stream, int srcFrameOffset, int startIdx, int count, int circularHead) {
  int16_t *skipN = stream->skipNBuf;
  int maxRequired = stream->maxRequired;
  int skip = stream->gridSnapSkip;
  uint32_t invMagic = stream->gridSnapInvMagic;

  int writeIdx = circularHead + startIdx;
  if (writeIdx >= maxRequired) writeIdx -= maxRequired;

  /* gs=1 direct-index branch: ceil(2^32/1) is not representable. */
  int skipMax = (skip == 1) ? maxRequired
      : (int)((uint64_t)(uint32_t)maxRequired * invMagic >> 32);
  int skipWriteIdx = (skip == 1) ? writeIdx
      : (int)((uint64_t)(uint32_t)writeIdx * invMagic >> 32);

  int count1 = maxRequired - writeIdx;
  if (count1 > count) count1 = count;
  int count2 = count - count1;

  pyramidicInputRun src;
  pyramidicInputPagesSeek(stream, srcFrameOffset + startIdx, &src);

  int segCounts[2] = { count1, count2 };
  int segSkipIdx[2] = { skipWriteIdx, 0 };
  for (int seg = 0; seg < 2; seg++) {
    int segLen = segCounts[seg];
    if (segLen <= 0) break;
    int idx = segSkipIdx[seg];
    int groups = (skip == 1) ? segLen
        : (int)((uint64_t)(uint32_t)segLen * invMagic >> 32);
    for (int i = 0; i < groups; i++) {
      int32_t groupSum = inputGroupSum(&src, skip);
      int16_t skipVal = (int16_t)(groupSum >> 5);
      skipN[idx] = skipVal;
      skipN[idx + skipMax] = skipVal;
      idx++;
    }
    int tail = segLen - skip * groups;
    if (tail > 0) pyramidicInputPagesAdvance(&src, tail);
  }
}

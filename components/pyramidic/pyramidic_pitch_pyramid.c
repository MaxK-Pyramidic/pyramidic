/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core — pitch engine: unified PYRAMID (>=22.05 kHz) eager
bC + k*s3 mirror rings, L0 coarse AMDF, and unconditional q1+q3 masked AMDF
step-6 middle search (isAbove2x = effectiveSpeedQ15 >= 65536). */

#include <stddef.h>
#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"
#include "pyramidic_pitch_internal.h"

/* Unified pyramid ring helpers (all >=22.05 kHz rates, C = 3*floor(F/11025),
k = C/3). One pass per C-frame coarse box writes k s3 entries and one bC entry:
each output entry is the exact integer mean of its raw input frames (stereo sums
L+R and divides by 2*stride; mono divides by stride), truncating toward zero.
The bC mean accumulates the raw C-frame sum directly (never truncated s3 means).
k == 4 (44.1/48 kHz) uses compile-time constant / 24 and / 12 multiply-high to
avoid runtime hardware divides. */
static inline __attribute__((always_inline)) void unifRingAppendStereo(
    const short *in, int nBoxes, int k,
    int16_t *s3, int16_t *s3Mirror,
    int16_t *bC, int16_t *bCMirror) {
  for (int i = 0; i < nBoxes; i++) {
    int32_t acc = 0;
    for (int j = 0; j < k; j++) {
      int32_t r = (int32_t)in[0] + in[1] + in[2] + in[3] + in[4] + in[5];
      int16_t v = (int16_t)(r / 6);
      s3[j] = v;
      s3Mirror[j] = v;
      acc += r;
      in += 6;
    }
    int16_t vb = __builtin_expect(k == 4, 1)
        ? (int16_t)(acc / 24)
        : (int16_t)(acc / (6 * k));
    *bC++ = vb;
    *bCMirror++ = vb;
    s3 += k;
    s3Mirror += k;
  }
}

static inline __attribute__((always_inline)) void unifRingAppendMono(
    const short *in, int nBoxes, int k,
    int16_t *s3, int16_t *s3Mirror,
    int16_t *bC, int16_t *bCMirror) {
  for (int i = 0; i < nBoxes; i++) {
    int32_t acc = 0;
    for (int j = 0; j < k; j++) {
      int32_t r = (int32_t)in[0] + in[1] + in[2];
      int16_t v = (int16_t)(r / 3);
      s3[j] = v;
      s3Mirror[j] = v;
      acc += r;
      in += 3;
    }
    int16_t vb = __builtin_expect(k == 4, 1)
        ? (int16_t)(acc / 12)
        : (int16_t)(acc / (3 * k));
    *bC++ = vb;
    *bCMirror++ = vb;
    s3 += k;
    s3Mirror += k;
  }
}

/* Stream nBoxes consecutive C-frame coarse boxes from paged input at stageOff
into the unified 2x mirror rings (used by cold rebuild and cold mono append). */
static inline __attribute__((always_inline)) void unifRingStreamBoxes(
    pyramidicStream stream, int stageOff, int nBoxes, int startHead,
    int nC, int C, int k, int ch) {
  int n3 = nC * k;
  int16_t *bCRing = stream->skipNBuf;
  int16_t *s3Ring = stream->skip3Buf;
  int head = startHead;
  int rem = nBoxes;
  pyramidicInputRun run;
  pyramidicInputPagesSeek(stream, stageOff, &run);
  while (rem > 0) {
    int avail = 0;
    const short *p = pyramidicInputPagesPeek(&run, &avail);
    int batch = __builtin_expect(k == 4, 1) ? (avail / 12) : (avail / C);
    if (batch > rem) batch = rem;
    int room = nC - head;
    if (batch > room) batch = room;
    /* 136 = max C (135 at 500 kHz), rounded up even for alignment. */
    short group[2 * 136];
    const short *srcPtr = p;
    int count = batch;
    int fromPeek = (count > 0);
    if (!fromPeek) {
      pyramidicInputPagesReadRun(&run, group, C);
      srcPtr = group;
      count = 1;
    }
    if (ch == 2) {
      unifRingAppendStereo(srcPtr, count, k,
                           s3Ring + head * k, s3Ring + n3 + head * k,
                           bCRing + head, bCRing + nC + head);
    } else if (ch == 1) {
      unifRingAppendMono(srcPtr, count, k,
                         s3Ring + head * k, s3Ring + n3 + head * k,
                         bCRing + head, bCRing + nC + head);
    }
    if (fromPeek) {
      pyramidicInputPagesAdvance(&run, count * C);
    }
    head += count;
    if (head >= nC) head -= nC;
    rem -= count;
  }
}

/* Full-rebuild path (PYRAMIDIC_COLD_SECTION): stream nC C-frame boxes into
the unified 2x mirror rings. Runs once per stream or on non-C-multiple delta. */
static PYRAMIDIC_COLD_SECTION void unifRingDecimRebuild(
    pyramidicStream stream, int frameOffset, int maxRequired, int ch,
    int C, int k) {
  int nC = maxRequired / C;
  unifRingStreamBoxes(stream, frameOffset, nC, 0, nC, C, k, ch);
  stream->pyrIncrHead = 0;
  stream->pyrIncrAbsStart = stream->pyrAbsConsumed + (uint64_t)frameOffset;
  stream->pyrIncrValid = 1;
}

/* Hot straddle helper (<=96 kHz, C <= 24, 96 B stack): isolated noinline so
unifRingDecimAppendStereo() inlines unifRingAppendStereo() once instead of
twice. Tradeoff: +1 call per ~512 stereo frames (~2.5% of boxes); pinned in
IRAM so page straddles avoid Flash misses. */
static IRAM_ATTR __attribute__((noinline)) void unifRingReadAndAppendStereo(
    pyramidicInputRun *run, int C, int k,
    int16_t *s3, int16_t *s3Mirror,
    int16_t *bC, int16_t *bCMirror) {
  short group[2 * 24];
  pyramidicInputPagesReadRun(run, group, C);
  unifRingAppendStereo(group, 1, k, s3, s3Mirror, bC, bCMirror);
}

/* Cold fallback for wide-rate (>96 kHz, C > 24) stereo boundary straddles:
isolates the 544 B (2 * 136 shorts) stack buffer out of IRAM. */
static PYRAMIDIC_COLD_SECTION void unifRingReadAndAppendWideStereo(
    pyramidicInputRun *run, int C, int k,
    int16_t *s3, int16_t *s3Mirror,
    int16_t *bC, int16_t *bCMirror) {
  /* 136 = max C (135 at 500 kHz), rounded up even for alignment. */
  short group[2 * 136];
  pyramidicInputPagesReadRun(run, group, C);
  unifRingAppendStereo(group, 1, k, s3, s3Mirror, bC, bCMirror);
}

/* Hot incremental stereo append (6 register-passed args, zero stack args;
straddles delegate to noinline IRAM/cold helpers so unifRingAppendStereo is
inlined once and no 96 B group[] sits on this frame). */
static IRAM_ATTR __attribute__((noinline)) void unifRingDecimAppendStereo(
    pyramidicStream stream, int stageOff, int kBoxes, int oldHead,
    int nC, int k) {
  int C = 3 * k;
  int n3 = nC * k;
  int16_t *bCRing = stream->skipNBuf;
  int16_t *s3Ring = stream->skip3Buf;
  int head = oldHead;
  int rem = kBoxes;
  pyramidicInputRun run;
  pyramidicInputPagesSeek(stream, stageOff, &run);
  while (rem > 0) {
    int avail = 0;
    const short *p = pyramidicInputPagesPeek(&run, &avail);
    int batch = __builtin_expect(k == 4, 1) ? (avail / 12) : (avail / C);
    if (batch > rem) batch = rem;
    int room = nC - head;
    if (batch > room) batch = room;
    if (__builtin_expect(batch > 0, 1)) {
      unifRingAppendStereo(p, batch, k,
                           s3Ring + head * k, s3Ring + n3 + head * k,
                           bCRing + head, bCRing + nC + head);
      pyramidicInputPagesAdvance(&run, batch * C);
      head += batch;
      rem -= batch;
    } else {
      if (__builtin_expect(C <= 24, 1)) {
        unifRingReadAndAppendStereo(&run, C, k,
                                    s3Ring + head * k, s3Ring + n3 + head * k,
                                    bCRing + head, bCRing + nC + head);
      } else {
        unifRingReadAndAppendWideStereo(&run, C, k,
                                        s3Ring + head * k, s3Ring + n3 + head * k,
                                        bCRing + head, bCRing + nC + head);
      }
      head += 1;
      rem -= 1;
    }
    if (head >= nC) head -= nC;
  }
}

/* Cold incremental mono append (6 args: fits a10..a15; keeps mono box
decimation completely out of IRAM). */
static PYRAMIDIC_COLD_SECTION void unifRingDecimAppendMono(
    pyramidicStream stream, int stageOff, int kBoxes, int oldHead,
    int nC, int k) {
  unifRingStreamBoxes(stream, stageOff, kBoxes, oldHead, nC, 3 * k, k, 1);
}

/* L0 coarse search for the unified PYRAMID route (>=22.05 kHz up to 500 kHz):
AMDF over C-frame box means (C=6..135); coarseMaxP = maxPeriod/C stays 56-84
(peak at 32,760 Hz, C=6, maxPeriod=504), diff <= ~5.5M, cross-product <= ~462M
< 2^32. Ties lose (strict <). Specializes the common boxStride == 12 divides. */
static int coarseSearchSkipCBoxes(const int16_t *b, int boxStride,
                                  int minPeriod, int maxPeriod) {
  int coarseMinP = __builtin_expect(boxStride == 12, 1)
      ? (minPeriod / 12) : (minPeriod / boxStride);
  int coarseMaxP = __builtin_expect(boxStride == 12, 1)
      ? (maxPeriod / 12) : (maxPeriod / boxStride);
  if (coarseMinP < 1) coarseMinP = 1;
  if (coarseMinP > coarseMaxP) return 0;
  int bestDecP = coarseMinP;
  unsigned long bestDiff = 0;
  for (int i = 0; i < coarseMinP; i++) {
    bestDiff += (unsigned long)__builtin_abs(b[i] - b[i + coarseMinP]);
  }
  for (int decP = coarseMinP + 1; decP <= coarseMaxP; decP++) {
    unsigned long diff = 0;
    for (int i = 0; i < decP; i++) {
      diff += (unsigned long)__builtin_abs(b[i] - b[i + decP]);
    }
    if (diff * (unsigned long)bestDecP <
        bestDiff * (unsigned long)decP) {
      bestDiff = diff;
      bestDecP = decP;
    }
  }
  return bestDecP * boxStride;
}

/* Crossfade window in s3 entries: ceil(computeFineWindow / 3), capped to P/3
and floored at 1. Middle-stage cell s3=3 is fixed independent of gs/C. */
static inline __attribute__((always_inline)) int pyrMidSkip3W3(
    int P, int isAbove2x, int skipRatio, int gs, uint32_t invMagic) {
  int ev3 = P / 3;
  if (ev3 < 1) ev3 = 1;
  int window = computeFineWindow(P, isAbove2x, skipRatio, gs, invMagic);
  int w3 = (window + 2) / 3;
  if (w3 > ev3) w3 = ev3;
  if (w3 < 1) w3 = 1;
  return w3;
}

/* q1+q3 masked AMDF over s3 boxes (evaluating q1=[b0,b1) and q3=[b2,W) while
skipping q0=[0,b0) and q2=[b1,b2), on a single flat step-6 lattice with
2*coarseSkip radius and 896/499 two-stage gating) is used across all speeds.
Overflow bounds at <=48 kHz (w3<=246, |diff|<=65535, n<=122): full sum <= ~8.0M,
quarter gate <= ~854M, half gate <= ~238M (4k+4k+2 subset, <=61 taps),
comparator <= ~244M — all < 2^32. Rates >48 kHz use
level2SearchHs13P0S0RadiusWide(). swHs13P0Geom & swHs13P0Geometry() live in
pyramidic_internal.h. */

/* One masked run over local ordinals j0..j0+len-1, selecting j with
(j & mask) == res. Explicit trip count lowers to a hardware loop. */
static inline uint32_t swHs13P0Run(const int16_t *s3, int off, int start,
                                   int len, int j0, int mask, int res) {
  int k = (res - (j0 & mask)) & mask;
  int stride = mask + 1;
  int n = (k < len) ? ((len - k + mask) / stride) : 0;
  uint32_t s = 0;
  for (int j = 0; j < n; j++) {
    int i = start + k;
    s += (uint32_t)__builtin_abs(s3[i] - s3[i + off]);
    k += stride;
  }
  return s;
}

/* Exact unpruned q1+q3 AMDF baseline sum (used for anchorP). */
static inline uint32_t swHs13P0SumFull(const int16_t *s3, int off,
                                       const swHs13P0Geom *g) {
  uint32_t s = 0;
  for (int k = 0; k < g->q1Len; k++) {
    int i = g->q1Start + k;
    s += (uint32_t)__builtin_abs(s3[i] - s3[i + off]);
  }
  for (int k = 0; k < g->q3Len; k++) {
    int i = g->q3Start + k;
    s += (uint32_t)__builtin_abs(s3[i] - s3[i + off]);
  }
  return s;
}

/* Exact 2-tap fallback for g->n <= 2 (W=4 or 5: q1Len==1 && q3Len==1 always). */
static inline uint32_t swHs13P0Sum2(const int16_t *s3, int off,
                                    const swHs13P0Geom *g) {
  return (uint32_t)__builtin_abs(s3[g->q1Start] - s3[g->q1Start + off])
       + (uint32_t)__builtin_abs(s3[g->q3Start] - s3[g->q3Start + off]);
}

/* Combine q1 and q3 ordinal-phase runs with global ordinal continuity
(j0 = g->q1Len for q3). */
static inline uint32_t swHs13P0SumClass(const int16_t *s3, int off,
                                        const swHs13P0Geom *g,
                                        int mask, int res) {
  uint32_t s = swHs13P0Run(s3, off, g->q1Start, g->q1Len, 0, mask, res);
  s += swHs13P0Run(s3, off, g->q3Start, g->q3Len, g->q1Len, mask, res);
  return s;
}

/* Two-stage mid-flight gate for q1+q3 masked AMDF (multipliers are Q8:
256 = 1.0x):
- Quarter pre-gate on 4k subset: 896 (3.50x). Multi-source measurement on the
full window gives ~75-85% aggregated candidate prune at <1% false-prune;
adopted from measurement (+0.6-0.8% throughput).
- Half gate on 4k + 4k+2 subset: 499 (1.95x). Multi-source, multi-speed sweep:
499 prunes 76.6% at 0.61% false-prune (113.9 net cycles saved); 505 gave
+2.5pp prune at 0.87% false-prune and was not adopted. 1.95x sits below 2.0x
because the subsampled partial score is noisy; 499 stays within the 1%
false-prune budget.
Values inherited from the prior full-window walk (not re-measured on the
q1+q3 masked window). This unified masked path applies both unconditionally
across speeds. */
static inline int swHs13P0EvalCand(const int16_t *s3, int off,
                                   const swHs13P0Geom *g, uint32_t bestDiffS2,
                                   int bestN, uint32_t *diffOut) {
  if (__builtin_expect(g->n <= 2, 0)) {
    *diffOut = swHs13P0Sum2(s3, off, g);
    return 1;
  }
  uint32_t acc = swHs13P0SumClass(s3, off, g, 3, 0);
  if ((((acc >> 2) * 896u) >> 8) * (uint32_t)bestN >=
      bestDiffS2 * (uint32_t)g->n) {
    return 0;
  }
  acc += swHs13P0SumClass(s3, off, g, 3, 2);
  if ((((acc >> 2) * 499u) >> 8) * (uint32_t)bestN >=
      bestDiffS2 * (uint32_t)g->n) {
    return 0;
  }
  *diffOut = acc + swHs13P0SumClass(s3, off, g, 1, 1);
  return 1;
}

/* Wide-rate (>48 kHz) HS13 candidate evaluator using uint64_t products (same
896 quarter / 499 half Q8 gates as swHs13P0EvalCand()). */
static inline int swHs13P0EvalCandWide(const int16_t *s3, int off,
                                       const swHs13P0Geom *g,
                                       uint64_t bestDiffS2,
                                       int bestN, uint32_t *diffOut) {
  if (__builtin_expect(g->n <= 2, 0)) {
    *diffOut = swHs13P0Sum2(s3, off, g);
    return 1;
  }
  uint32_t acc = swHs13P0SumClass(s3, off, g, 3, 0);
  if ((((uint64_t)(acc >> 2) * 896u) >> 8) * (uint64_t)bestN >=
      bestDiffS2 * (uint64_t)g->n) {
    return 0;
  }
  acc += swHs13P0SumClass(s3, off, g, 3, 2);
  if ((((uint64_t)(acc >> 2) * 499u) >> 8) * (uint64_t)bestN >=
      bestDiffS2 * (uint64_t)g->n) {
    return 0;
  }
  *diffOut = acc + swHs13P0SumClass(s3, off, g, 1, 1);
  return 1;
}

/* Compute clamped step-6 lattice bounds [start, chi] around anchorP with
2*coarseSkip radius (half the width of the upstream 4*prevSkip refinement
radius). Rounds clo UP onto the lo_raw mod 6 lattice (not mod 6 == 0) so every
candidate matches the anchor's lattice phase. */
static inline void swHs13RadiusBounds(int anchorP, int minPeriod, int maxPeriod,
                                      int coarseSkip, int *startOut, int *chiOut) {
  int lo_raw = anchorP - 2 * coarseSkip;
  int hi_raw = anchorP + 2 * coarseSkip;
  int clo = lo_raw;
  if (clo < minPeriod) clo = minPeriod;
  if (clo < 3) clo = 3;
  int chi = hi_raw;
  if (chi > maxPeriod) chi = maxPeriod;
  *startOut = lo_raw + ((clo - lo_raw + 5) / 6) * 6;
  *chiOut = chi;
}

/* Wide-rate (>48 kHz) helper placed in .flash.text.cold without -Os cold flag:
frees 1,147 B of IRAM with zero impact at <=48 kHz while preserving -O3 hardware
loops and inlining for >48 kHz when executing from Flash via the instruction
cache. */
static PYRAMIDIC_FLASH_PERF_SECTION int level2SearchHs13P0S0RadiusWide(
    int16_t *s3, int anchorP, int minPeriod, int maxPeriod,
    int isAbove2x, int skipRatio, int gs, uint32_t invMagic,
    int coarseSkip) {
  swHs13P0Geom geom;
  int w0 = pyrMidSkip3W3(anchorP, isAbove2x, skipRatio, gs, invMagic);
  swHs13P0Geometry(w0, &geom);
  if (geom.n == 0) return anchorP;
  uint32_t bestDiff = swHs13P0SumFull(s3, anchorP / 3, &geom);
  uint64_t bestDiffS2W = (uint64_t)(bestDiff >> 2);
  int bestPeriod = anchorP;
  int bestN = geom.n;
  int start, chi;
  swHs13RadiusBounds(anchorP, minPeriod, maxPeriod, coarseSkip, &start, &chi);

  for (int P = start; P <= chi; P += 6) {
    if (P == anchorP) continue;
    swHs13P0Geom g;
    int w = pyrMidSkip3W3(P, isAbove2x, skipRatio, gs, invMagic);
    swHs13P0Geometry(w, &g);
    if (g.n == 0) continue;
    uint32_t diff;
    if (!swHs13P0EvalCandWide(s3, P / 3, &g, bestDiffS2W, bestN, &diff)) {
      continue;
    }
    if (((uint64_t)(diff >> 2) * (uint64_t)bestN) <
        bestDiffS2W * (uint64_t)g.n) {
      bestDiff = diff;
      bestDiffS2W = (uint64_t)(diff >> 2);
      bestPeriod = P;
      bestN = g.n;
    }
  }
  return bestPeriod;
}

/* Generalized-radius HS13 middle search for 22.05–48 kHz PYRAMID rates:
step-6 lattice, 2*coarseSkip radius (at 44.1/48 kHz, C=12 -> radius 24; half
the width of the upstream 4*prevSkip radius). >48 kHz rates dispatch to
.flash.text.cold level2SearchHs13P0S0RadiusWide(). */
static IRAM_ATTR int __attribute__((noinline)) level2SearchHs13P0S0Radius(
    int16_t *s3, int anchorP, int minPeriod, int maxPeriod,
    int isAbove2x, int skipRatio, int gs, uint32_t invMagic,
    int coarseSkip) {
  swHs13P0Geom geom;
  int w0 = pyrMidSkip3W3(anchorP, isAbove2x, skipRatio, gs, invMagic);
  swHs13P0Geometry(w0, &geom);
  if (geom.n == 0) return anchorP;
  uint32_t bestDiff = swHs13P0SumFull(s3, anchorP / 3, &geom);
  uint32_t bestDiffS2 = bestDiff >> 2;
  int bestPeriod = anchorP;
  int bestN = geom.n;
  int start, chi;
  swHs13RadiusBounds(anchorP, minPeriod, maxPeriod, coarseSkip, &start, &chi);

  for (int P = start; P <= chi; P += 6) {
    if (P == anchorP) continue;
    swHs13P0Geom g;
    int w = pyrMidSkip3W3(P, isAbove2x, skipRatio, gs, invMagic);
    swHs13P0Geometry(w, &g);
    if (g.n == 0) continue;
    uint32_t diff;
    if (!swHs13P0EvalCand(s3, P / 3, &g, bestDiffS2, bestN, &diff)) {
      continue;
    }
    if ((diff >> 2) * (uint32_t)bestN < bestDiffS2 * (uint32_t)g.n) {
      bestDiff = diff;
      bestDiffS2 = diff >> 2;
      bestPeriod = P;
      bestN = g.n;
    }
  }
  return bestPeriod;
}

/* Unified PYRAMID pitch search orchestrator for all >=22.05 kHz rates (44.1 and
48 kHz are ordinary k=4, C=12 cases; >48 kHz up to 500 kHz uses cold
level2SearchHs13P0S0RadiusWide()). Eliminates redundant divides via cached
skipNBufSize and single k==4 / coarseSkip==12 divide-by-12 specialization. */
IRAM_ATTR int __attribute__((noinline)) pyramidicFindPitchPeriodPyramid(
    pyramidicStream stream, int frameOffset,
    int minPeriod, int maxPeriod, int maxRequired) {
  int ch = stream->numChannels;
  int k = pyramidicCoarseK(stream->sampleRate);
  int coarseSkip = 3 * k;
  if (stream->skip3Buf == NULL || stream->skipNBuf == NULL ||
      coarseSkip < 3 || (ch != 1 && ch != 2)) {
    return minPeriod;
  }

  int nC = stream->skipNBufSize;
  const int depth = coarseSkip * nC;
  uint64_t absNow = stream->pyrAbsConsumed + (uint64_t)frameOffset;
  uint32_t d32 = 0;
  uint32_t kBoxes = 0;
  int doRebuild = 0;
  if (!stream->pyrIncrValid) {
    doRebuild = 1;
  } else if (absNow == stream->pyrIncrAbsStart) {
    /* Same window: reuse the retained rings on delta == 0. */
  } else if (absNow > stream->pyrIncrAbsStart) {
    uint64_t delta = absNow - stream->pyrIncrAbsStart;
    /* Check depth bound in 64-bit FIRST so divide below is strictly 32-bit
    (avoids pulling ROM __udivdi3/__umoddi3 on 32-bit targets). */
    if (delta > (uint64_t)depth) {
      doRebuild = 1;
    } else {
      d32 = (uint32_t)delta;
      kBoxes = __builtin_expect(coarseSkip == 12, 1)
          ? (d32 / 12u)
          : (d32 / (uint32_t)coarseSkip);
      if (kBoxes * (uint32_t)coarseSkip != d32) doRebuild = 1;
    }
  } else {
    doRebuild = 1;
  }
  if (doRebuild) {
    unifRingDecimRebuild(stream, frameOffset, maxRequired, ch,
                         coarseSkip, k);
  } else if (d32 > 0) {
    int stageOff = frameOffset + depth - (int)d32;
    int oldHead = stream->pyrIncrHead;
    int newHead = oldHead + (int)kBoxes;
    if (newHead >= nC) newHead -= nC;
    stream->pyrIncrHead = newHead;
    stream->pyrIncrAbsStart = absNow;
    if (__builtin_expect(ch == 2, 1)) {
      unifRingDecimAppendStereo(stream, stageOff, (int)kBoxes, oldHead, nC, k);
    } else {
      unifRingDecimAppendMono(stream, stageOff, (int)kBoxes, oldHead, nC, k);
    }
  }
  int16_t *bCWin = stream->skipNBuf + stream->pyrIncrHead;
  int16_t *s3Win = stream->skip3Buf + stream->pyrIncrHead * k;

  int p0 = coarseSearchSkipCBoxes(bCWin, coarseSkip, minPeriod, maxPeriod);
  if (p0 <= 0) p0 = minPeriod;

  /* Exactly 2.0x uses the >=2x search form (S >= 65536). */
  int isAbove2x = PYRAMIDIC_IS_GE2X_HANDLING(stream->effectiveSpeedQ15);
  int p2 = __builtin_expect(stream->sampleRate > 48000, 0)
      ? level2SearchHs13P0S0RadiusWide(s3Win, p0, minPeriod, maxPeriod,
                                       isAbove2x, stream->skipRatioQ8,
                                       stream->gridSnapSkip,
                                       stream->gridSnapInvMagic, coarseSkip)
      : level2SearchHs13P0S0Radius(s3Win, p0, minPeriod, maxPeriod,
                                   isAbove2x, stream->skipRatioQ8,
                                   stream->gridSnapSkip,
                                   stream->gridSnapInvMagic, coarseSkip);

  unsigned long finalDiff;
  int finalP = pyramidicRefineSkip3Winner(stream, frameOffset, p2, minPeriod,
                                 maxPeriod, &finalDiff);
  (void)finalDiff;
  return finalP;
}

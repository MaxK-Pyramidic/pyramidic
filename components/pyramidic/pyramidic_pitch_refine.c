/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core — pitch engine: unconditional q1+q3 masked AMDF ±2 fine
refinement (stereo joint 3-candidate IRAM path + mono cold path). */

#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"
#include "pyramidic_pitch_internal.h"

/* Two-cursor stereo AMDF over page runs (packed uint32_t pairs via lr2m).
Accumulates into local register d so u32_alias cannot alias *acc, restoring the
hardware loop and removing per-sample DRAM stores. */
static inline void inputAmdfStereo(pyramidicStream stream, int aOff, int bOff,
                                   int count, unsigned long *acc) {
  pyramidicInputRun a, b;
  int left = count;
  unsigned long d = 0;
  pyramidicInputPagesSeek(stream, aOff, &a);
  pyramidicInputPagesSeek(stream, bOff, &b);
  while (left > 0) {
    int na = 0, nb = 0;
    const short *ap = pyramidicInputPagesPeek(&a, &na);
    const short *bp = pyramidicInputPagesPeek(&b, &nb);
    int n = (na < nb) ? na : nb;
    if (n > left) n = left;
    if (n <= 0) break;
    {
      const u32_alias *a32 = (const u32_alias *)ap;
      const u32_alias *b32 = (const u32_alias *)bp;
      for (int j = 0; j < n; j++) {
        d += (unsigned long)__builtin_abs(lr2m(a32[j]) - lr2m(b32[j]));
      }
    }
    pyramidicInputPagesAdvance(&a, n);
    pyramidicInputPagesAdvance(&b, n);
    left -= n;
  }
  *acc += d;
}

typedef struct {
  int P, w, b0, b1, b2, n, valid;
  unsigned long diff;
} swCandMask;

typedef struct {
  int q1Lo, q1Hi, q3Lo, q3Hi;
} swQuadBounds;

static IRAM_ATTR __attribute__((noinline)) void swInputAmdfStereoSpan(
    pyramidicStream stream, int aOff, int bOff, int count, unsigned long *acc) {
  inputAmdfStereo(stream, aOff, bOff, count, acc);
}

/* Single-candidate masked stereo AMDF evaluating q1=[b0,b1) and q3=[b2,W)
while skipping q0=[0,b0) and q2=[b1,b2) (matching the L2 q1+q3 masked AMDF
geometry; subjective quality validated via multi-source listening). Two segments
reuse the same run cursors; local accumulator d avoids aliasing *diffOut inside
the loop. */
static IRAM_ATTR __attribute__((noinline)) void swMaskedAmdfStereoP0(
    pyramidicStream stream, int frameOffset, int P, int W,
    unsigned long *diffOut, int *nOut) {
  swHs13P0Geom g;
  swHs13P0Geometry(W, &g);  // Compute q1=[b0,b1), q3=[b2,W), and total tap count n.
  if (g.n == 0) {  // Window too small (W < 4) for masked evaluation.
    *diffOut = 0;
    *nOut = 0;
    return;
  }
  pyramidicInputRun a, b;  // a = reference stream cursor, b = lag-P candidate cursor.
  pyramidicInputPagesSeek(stream, frameOffset + g.q1Start, &a);  // Start at q1Begin.
  pyramidicInputPagesSeek(stream, frameOffset + P + g.q1Start, &b);  // Start at q1Begin + P.
  unsigned long d = 0;  // Local register sum; keeps u32_alias from aliasing *diffOut.
  int segLens[2] = { g.q1Len, g.q3Len };  // Segment 0 = q1, segment 1 = q3.
  for (int seg = 0; seg < 2; seg++) {
    if (seg == 1) {  // Transition from end of q1 to start of q3.
      int gap = g.q3Start - (g.q1Start + g.q1Len);  // Unmasked middle frames to skip.
      if (gap > 0) {
        pyramidicInputPagesAdvance(&a, gap);  // Skip middle without re-seeking from head.
        pyramidicInputPagesAdvance(&b, gap);
      } else if (gap < 0) {  // Defensive: run cursors cannot step backward; re-seek.
        pyramidicInputPagesSeek(stream, frameOffset + g.q3Start, &a);
        pyramidicInputPagesSeek(stream, frameOffset + P + g.q3Start, &b);
      }
    }
    int left = segLens[seg];  // Frames remaining in the current masked segment.
    while (left > 0) {
      int na = 0, nb = 0;  // Contiguous frames available on current page for a and b.
      const short *ap = pyramidicInputPagesPeek(&a, &na);
      const short *bp = pyramidicInputPagesPeek(&b, &nb);
      int chunk = (na < nb) ? na : nb;  // Bound run to the nearer page boundary.
      if (chunk > left) chunk = left;  // Clamp to remaining frames in this segment.
      if (chunk <= 0) break;  // Defensive underrun guard.
      const u32_alias *a32 = (const u32_alias *)ap;  // Packed L|R stereo frames.
      const u32_alias *b32 = (const u32_alias *)bp;
      for (int j = 0; j < chunk; j++) {  // Contiguous hardware-loopable AMDF pass.
        /* On-the-fly L+R mono diff. */
        d += (unsigned long)__builtin_abs(lr2m(a32[j]) - lr2m(b32[j]));
      }
      pyramidicInputPagesAdvance(&a, chunk);  // Step both cursors past consumed frames.
      pyramidicInputPagesAdvance(&b, chunk);
      left -= chunk;
    }
  }
  *diffOut = d;
  *nOut = g.n;  // Return actual tap count for window-normalized comparison.
}

/* Cold mono mirror of swMaskedAmdfStereoP0() (same q1+q3 mask and cursor logic). */
static PYRAMIDIC_COLD_SECTION void swMaskedAmdfMonoP0(
    pyramidicStream stream, int frameOffset, int P, int W,
    unsigned long *diffOut, int *nOut) {
  swHs13P0Geom g;
  swHs13P0Geometry(W, &g);
  if (g.n == 0) {
    *diffOut = 0;
    *nOut = 0;
    return;
  }
  pyramidicInputRun a, b;
  pyramidicInputPagesSeek(stream, frameOffset + g.q1Start, &a);
  pyramidicInputPagesSeek(stream, frameOffset + P + g.q1Start, &b);
  unsigned long d = 0;
  int segLens[2] = { g.q1Len, g.q3Len };
  for (int seg = 0; seg < 2; seg++) {
    if (seg == 1) {
      int gap = g.q3Start - (g.q1Start + g.q1Len);
      if (gap > 0) {
        pyramidicInputPagesAdvance(&a, gap);
        pyramidicInputPagesAdvance(&b, gap);
      } else if (gap < 0) {
        pyramidicInputPagesSeek(stream, frameOffset + g.q3Start, &a);
        pyramidicInputPagesSeek(stream, frameOffset + P + g.q3Start, &b);
      }
    }
    int left = segLens[seg];
    while (left > 0) {
      int na = 0, nb = 0;
      const short *ap = pyramidicInputPagesPeek(&a, &na);
      const short *bp = pyramidicInputPagesPeek(&b, &nb);
      int chunk = (na < nb) ? na : nb;
      if (chunk > left) chunk = left;
      if (chunk <= 0) break;
      for (int j = 0; j < chunk; j++) {
        d += (unsigned long)__builtin_abs((int32_t)ap[j] - (int32_t)bp[j]);
      }
      pyramidicInputPagesAdvance(&a, chunk);
      pyramidicInputPagesAdvance(&b, chunk);
      left -= chunk;
    }
  }
  *diffOut = d;
  *nOut = g.n;
}

/* Joint 3-candidate stereo AMDF over one contiguous masked span. Because the
pyramid narrows fine refinement to ±2, this helper evaluates the ±1 triple
(p2-1, p2, p2+1) jointly via on-the-fly lr2m(); callers follow up with one
directional ±2 step when ±1 wins, allowing eviction of the pre-downmixed mono
audio buffer with no speed penalty. Uses a 2-sample sliding window (m_m1, m_0)
plus one new lag sample (m_p1) per iteration; pre-reading 2 frames from candRun
leaves it 2 frames ahead of curRun+p2-1 on exit, so callers skipping a gap >= 2
between q1 and q3 advance curRun by gap and candRun by gap-2. Local scalars
a_m1, a_0, a_p1 prevent u32_alias from aliasing the output pointers (removing
5 DRAM ops/sample inside the inner loop). */
static IRAM_ATTR __attribute__((noinline)) void swJointSpanStereoP0(
    pyramidicInputRun *curRun, pyramidicInputRun *candRun, int len,
    unsigned long *dm1, unsigned long *d0, unsigned long *dp1) {
  short init[4] __attribute__((aligned(4)));  // 4-byte aligned for packed u32_alias reads.
  pyramidicInputPagesReadRun(candRun, init, 2);  // Prime p2-1 and p2; candRun now sits at p2+1.
  int32_t m_m1 = lr2m(*(u32_alias *)&init[0]);  // Lag sample for p2-1.
  int32_t m_0  = lr2m(*(u32_alias *)&init[2]);  // Lag sample for p2.
  unsigned long a_m1 = 0, a_0 = 0, a_p1 = 0;  // Local register sums (no pointer aliasing).
  int i = 0;
  while (i < len) {
    int nc = 0, nk = 0;
    const short *cp = pyramidicInputPagesPeek(curRun, &nc);
    const short *kp = pyramidicInputPagesPeek(candRun, &nk);
    int chunk = (nc < nk) ? nc : nk;  // Bound run to the nearer page boundary.
    if (chunk > len - i) chunk = len - i;
    if (chunk <= 0) break;  // Defensive underrun guard.
    const u32_alias *cur = (const u32_alias *)cp;
    const u32_alias *cand = (const u32_alias *)kp;
    for (int j = 0; j < chunk; j++) {
      int32_t ref = lr2m(cur[j]);
      int32_t m_p1 = lr2m(cand[j]);  // Lag sample for p2+1.
      a_m1 += (unsigned long)__builtin_abs(ref - m_m1);
      a_0  += (unsigned long)__builtin_abs(ref - m_0);
      a_p1 += (unsigned long)__builtin_abs(ref - m_p1);
      m_m1 = m_0;  // Shift sliding window: 2 values reused, 1 read.
      m_0  = m_p1;
    }
    pyramidicInputPagesAdvance(curRun, chunk);
    pyramidicInputPagesAdvance(candRun, chunk);
    i += chunk;
  }
  *dm1 += a_m1;
  *d0  += a_0;
  *dp1 += a_p1;
}

/* 5-arg edge-tail helper (register-passed, zero stack args; reached only on
~33.2% of 3.0x periods, 205/617 measured, when c[0].w != c[2].w). By
monotonicity, c[0] has no right tails and c[2] has no left tails, while c[1]
may have both. */
static IRAM_ATTR __attribute__((noinline)) void swStereoEdgeTailsP0(
    pyramidicStream stream, int frameOffset, const swCandMask *c,
    const swQuadBounds *qb, unsigned long *acc) {
  int candP = c->P;
  if (c->b0 < qb->q1Lo) {
    swInputAmdfStereoSpan(stream, frameOffset + c->b0,
                          frameOffset + candP + c->b0, qb->q1Lo - c->b0, acc);
  }
  if (c->b1 > qb->q1Hi) {
    swInputAmdfStereoSpan(stream, frameOffset + qb->q1Hi,
                          frameOffset + candP + qb->q1Hi, c->b1 - qb->q1Hi, acc);
  }
  if (c->b2 < qb->q3Lo) {
    swInputAmdfStereoSpan(stream, frameOffset + c->b2,
                          frameOffset + candP + c->b2, qb->q3Lo - c->b2, acc);
  }
  if (c->w > qb->q3Hi) {
    swInputAmdfStereoSpan(stream, frameOffset + qb->q3Hi,
                          frameOffset + candP + qb->q3Hi, c->w - qb->q3Hi, acc);
  }
}

/* Outlined boundary fallback (reached only at minPeriod/maxPeriod or W < 4). */
static IRAM_ATTR __attribute__((noinline)) void swStereoBoundaryFallbackP0(
    pyramidicStream stream, int frameOffset, swCandMask c[3]) {
  /* Evaluate in exact historical order: center (c[1]), -1 (c[0]), +1 (c[2]). */
  if (c[1].valid) swMaskedAmdfStereoP0(stream, frameOffset, c[1].P, c[1].w, &c[1].diff, &c[1].n);
  if (c[0].valid) swMaskedAmdfStereoP0(stream, frameOffset, c[0].P, c[0].w, &c[0].diff, &c[0].n);
  if (c[2].valid) swMaskedAmdfStereoP0(stream, frameOffset, c[2].P, c[2].w, &c[2].diff, &c[2].n);
}

/* Cold >96 kHz (maxPeriod > 1,476) 64-bit comparator split out of IRAM so
swRefineMaskedCoreStereoP0() and MonoP0() emit only 32-bit multiplies inline. */
static PYRAMIDIC_COLD_SECTION int swFineWinsWide(
    unsigned long dm, int w, unsigned long bestDiff, int bestW) {
  return (uint64_t)(dm >> 5) * (uint64_t)bestW <
         (uint64_t)(bestDiff >> 5) * (uint64_t)w;
}

static inline __attribute__((always_inline)) int swFineWinsRefine(
    unsigned long dm, int w, unsigned long bestDiff, int bestW, int use32) {
  if (__builtin_expect(use32, 1)) {
    return (dm >> 5) * (unsigned long)bestW < (bestDiff >> 5) * (unsigned long)w;
  }
  return swFineWinsWide(dm, w, bestDiff, bestW);
}

/* Outlined !sameWin (~33.2% of 3.0x periods, 205/617 measured, plus <2.0x)
and boundary fallback path for swRefineMaskedCoreStereoP0() (6 register-passed
args, zero stack args). #pragma GCC unroll 1 prevents 3x inline duplication of
computeFineWindow() and swHs13P0Geometry(), trimming IRAM and spill pressure
across both functions. */
static IRAM_ATTR int __attribute__((noinline)) swRefineMaskedSlowStereoP0(
    pyramidicStream stream, int frameOffset, int p2, int minPeriod, int maxPeriod,
    unsigned long *bestDiffOut) {
  int isAbove2x = PYRAMIDIC_IS_GE2X_HANDLING(stream->effectiveSpeedQ15);
  int gs = stream->gridSnapSkip;
  int skipRatio = stream->skipRatioQ8;
  uint32_t invMagic = stream->gridSnapInvMagic;
  int use32 = (maxPeriod <= PYRAMIDIC_FINE32_MASKED_PERIOD_MAX);
  swCandMask c[3];
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
  for (int i = 0; i < 3; i++) {
    int P = p2 + (i - 1);
    c[i].P = P;
    c[i].diff = 0;
    c[i].valid = (P >= minPeriod && P <= maxPeriod);
    if (c[i].valid) {
      swHs13P0Geom g;
      c[i].w = computeFineWindow(P, isAbove2x, skipRatio, gs, invMagic);
      swHs13P0Geometry(c[i].w, &g);
      c[i].b0 = g.q1Start;
      c[i].b1 = g.q1Start + g.q1Len;
      c[i].b2 = g.q3Start;
      c[i].n = g.n;
      if (g.n == 0) c[i].valid = 0;
    } else {
      c[i].w = 0;
      c[i].b0 = 0;
      c[i].b1 = 0;
      c[i].b2 = 0;
      c[i].n = 0;
    }
  }

  /* By proven monotonicity (c[0].{w,b0,b1,b2} <= c[1] <= c[2]), allValid
  yields exact quad intersection bounds without a min/max loop. */
  int allValid = (p2 - 1 >= minPeriod && p2 + 1 <= maxPeriod && c[0].n > 0);
  swQuadBounds qb = { 0, 0, 0, 0 };
  int q1Len = 0, q3Len = 0;
  if (allValid) {
    qb.q1Lo = c[2].b0;
    qb.q1Hi = c[0].b1;
    qb.q3Lo = c[2].b2;
    qb.q3Hi = c[0].w;
    q1Len = qb.q1Hi - qb.q1Lo;
    q3Len = qb.q3Hi - qb.q3Lo;
  }

  if (allValid && q1Len > 0 && q3Len > 0) {
    pyramidicInputRun curRun, candRun;
    pyramidicInputPagesSeek(stream, frameOffset + qb.q1Lo, &curRun);
    pyramidicInputPagesSeek(stream, frameOffset + (p2 - 1) + qb.q1Lo, &candRun);
    swJointSpanStereoP0(&curRun, &candRun, q1Len, &c[0].diff, &c[1].diff, &c[2].diff);
    int gap = qb.q3Lo - qb.q1Hi;
    if (gap >= 2) {
      pyramidicInputPagesAdvance(&curRun, gap);
      pyramidicInputPagesAdvance(&candRun, gap - 2);
    } else {
      pyramidicInputPagesSeek(stream, frameOffset + qb.q3Lo, &curRun);
      pyramidicInputPagesSeek(stream, frameOffset + (p2 - 1) + qb.q3Lo, &candRun);
    }
    swJointSpanStereoP0(&curRun, &candRun, q3Len, &c[0].diff, &c[1].diff, &c[2].diff);

    if (__builtin_expect(c[0].w != c[2].w, 1)) {
      /* Monotonicity guarantees c[0] has only left tails and c[2] only right
      tails; reusing noinline swStereoEdgeTailsP0() trims inline IRAM and spill
      pressure on the !sameWin path. */
      swStereoEdgeTailsP0(stream, frameOffset, &c[0], &qb, &c[0].diff);
      swStereoEdgeTailsP0(stream, frameOffset, &c[1], &qb, &c[1].diff);
      swStereoEdgeTailsP0(stream, frameOffset, &c[2], &qb, &c[2].diff);
    }
  } else {
    swStereoBoundaryFallbackP0(stream, frameOffset, c);
  }

  /* Match exact candidate order: p2 (c[1]), p2-1 (c[0]), p2+1 (c[2]). */
  int bestP = p2;
  unsigned long bestDiff = 0;
  int bestN = 0;
  int first = 1;
  if (c[1].valid) {
    bestP = c[1].P; bestDiff = c[1].diff; bestN = c[1].n; first = 0;
  }
  if (c[0].valid && (first || swFineWinsRefine(c[0].diff, c[0].n, bestDiff, bestN, use32))) {
    bestP = c[0].P; bestDiff = c[0].diff; bestN = c[0].n; first = 0;
  }
  if (c[2].valid && (first || swFineWinsRefine(c[2].diff, c[2].n, bestDiff, bestN, use32))) {
    bestP = c[2].P; bestDiff = c[2].diff; bestN = c[2].n; first = 0;
  }
  if (first || bestP == p2) {
    if (bestDiffOut) *bestDiffOut = bestDiff;
    return p2;
  }
  int farOff = (bestP == p2 - 1) ? (p2 - 2) : (p2 + 2);
  if (farOff >= minPeriod && farOff <= maxPeriod) {
    int W = computeFineWindow(farOff, isAbove2x, skipRatio, gs, invMagic);
    unsigned long dfar = 0;
    int nfar = 0;
    swMaskedAmdfStereoP0(stream, frameOffset, farOff, W, &dfar, &nfar);
    if (nfar > 0 && swFineWinsRefine(dfar, nfar, bestDiff, bestN, use32)) {
      bestP = farOff; bestDiff = dfar; bestN = nfar;
    }
  }
  if (bestDiffOut) *bestDiffOut = bestDiff;
  return bestP;
}

/* Two-phase 3+1 ±2 stereo fine refinement over q1+q3 masked AMDF windows.
Phase 1 evaluates p2-1/p2/p2+1 jointly via swJointSpanStereoP0(); Phase 2
checks one directional ±2 step (p2-2 or p2+2) only when ±1 wins. Multi-source
48 kHz measurement (prior unmasked fine stage) found 86.5% of corrections
within ±1 (~38% at 0, ~48% at ±1) and 94.5% within ±2: ~3.5xP total AMDF adds
vs. 5xP for a flat 5-way (~30% fewer adds, >60% fewer stream reads), avoiding
5-way register pressure.
The inline fast path handles same-window triples (w0 == w2 => w0 == w1 == w2
by monotonicity), keeping c[3]/qb off the stack; unequal windows and boundary
cases delegate to outlined swRefineMaskedSlowStereoP0(). */
static IRAM_ATTR int __attribute__((noinline)) swRefineMaskedCoreStereoP0(
    pyramidicStream stream, int frameOffset, int p2, int minPeriod, int maxPeriod,
    int isAbove2x, int gs, int skipRatio, uint32_t invMagic,
    unsigned long *bestDiffOut) {
  if (__builtin_expect(p2 - 1 >= minPeriod && p2 + 1 <= maxPeriod, 1)) {
    int w0 = computeFineWindow(p2 - 1, isAbove2x, skipRatio, gs, invMagic);
    int w2 = computeFineWindow(p2 + 1, isAbove2x, skipRatio, gs, invMagic);
    /* Fast path (66.8% of 3.0x periods, 412/617 measured): by monotonicity
    w0 == w1 == w2, so one geometry call suffices, c[3]/qb stay off the stack,
    and equal tap counts make the center comparison multiply-free. */
    if (__builtin_expect(w0 == w2 && w0 >= 4, 1)) {
      swHs13P0Geom g;
      swHs13P0Geometry(w0, &g);
      if (__builtin_expect(g.q1Len > 0 && g.q3Len > 0, 1)) {
        unsigned long d0 = 0, d1 = 0, d2 = 0;
        pyramidicInputRun curRun, candRun;
        pyramidicInputPagesSeek(stream, frameOffset + g.q1Start, &curRun);
        pyramidicInputPagesSeek(stream, frameOffset + (p2 - 1) + g.q1Start, &candRun);
        swJointSpanStereoP0(&curRun, &candRun, g.q1Len, &d0, &d1, &d2);
        int gap = g.q3Start - (g.q1Start + g.q1Len);
        if (gap >= 2) {
          pyramidicInputPagesAdvance(&curRun, gap);
          pyramidicInputPagesAdvance(&candRun, gap - 2);
        } else {
          pyramidicInputPagesSeek(stream, frameOffset + g.q3Start, &curRun);
          pyramidicInputPagesSeek(stream, frameOffset + (p2 - 1) + g.q3Start, &candRun);
        }
        swJointSpanStereoP0(&curRun, &candRun, g.q3Len, &d0, &d1, &d2);

        int bestP = p2;  // Tiebreak order matches slow path: p2, p2-1, p2+1.
        unsigned long bestDiff = d1;
        if ((d0 >> 5) < (bestDiff >> 5)) {  // >> 5 matches swFineWinsRefine() truncation.
          bestP = p2 - 1; bestDiff = d0;
        }
        if ((d2 >> 5) < (bestDiff >> 5)) {
          bestP = p2 + 1; bestDiff = d2;
        }
        if (bestP == p2) {
          if (bestDiffOut) *bestDiffOut = bestDiff;
          return p2;
        }
        int farOff = (bestP == p2 - 1) ? (p2 - 2) : (p2 + 2);
        if (farOff >= minPeriod && farOff <= maxPeriod) {
          int use32 = (maxPeriod <= PYRAMIDIC_FINE32_MASKED_PERIOD_MAX);
          int W = computeFineWindow(farOff, isAbove2x, skipRatio, gs, invMagic);
          unsigned long dfar = 0;
          int nfar = 0;
          swMaskedAmdfStereoP0(stream, frameOffset, farOff, W, &dfar, &nfar);
          if (nfar > 0 && swFineWinsRefine(dfar, nfar, bestDiff, g.n, use32)) {
            bestP = farOff; bestDiff = dfar;
          }
        }
        if (bestDiffOut) *bestDiffOut = bestDiff;
        return bestP;
      }
    }
  }
  return swRefineMaskedSlowStereoP0(stream, frameOffset, p2, minPeriod,
                                    maxPeriod, bestDiffOut);
}

/* Cold mono mirror of the two-phase 3+1 ±2 masked refinement (evaluates each
candidate individually in p2, p2-1, p2+1 order, then optional ±2 step). */
static PYRAMIDIC_COLD_SECTION int swRefineMaskedCoreMonoP0(
    pyramidicStream stream, int frameOffset, int p2, int minPeriod, int maxPeriod,
    int isAbove2x, int gs, int skipRatio, uint32_t invMagic,
    unsigned long *bestDiffOut) {
  int use32 = (maxPeriod <= PYRAMIDIC_FINE32_MASKED_PERIOD_MAX);
  int bestP = p2;
  unsigned long bestDiff = 0;
  int bestN = 0;
  int first = 1;
  for (int k = 0; k < 3; k++) {
    int P = (k == 0) ? p2 : (k == 1 ? p2 - 1 : p2 + 1);
    if (P < minPeriod || P > maxPeriod) continue;
    int W = computeFineWindow(P, isAbove2x, skipRatio, gs, invMagic);
    unsigned long dm = 0;
    int n = 0;
    swMaskedAmdfMonoP0(stream, frameOffset, P, W, &dm, &n);
    if (n == 0) continue;
    if (first || swFineWinsRefine(dm, n, bestDiff, bestN, use32)) {
      bestP = P; bestDiff = dm; bestN = n; first = 0;
    }
  }
  if (first || bestP == p2) {
    if (bestDiffOut) *bestDiffOut = bestDiff;
    return p2;
  }
  int farOff = (bestP == p2 - 1) ? (p2 - 2) : (p2 + 2);
  if (farOff >= minPeriod && farOff <= maxPeriod) {
    int W = computeFineWindow(farOff, isAbove2x, skipRatio, gs, invMagic);
    unsigned long dfar = 0;
    int nfar = 0;
    swMaskedAmdfMonoP0(stream, frameOffset, farOff, W, &dfar, &nfar);
    if (nfar > 0 && swFineWinsRefine(dfar, nfar, bestDiff, bestN, use32)) {
      bestP = farOff; bestDiff = dfar; bestN = nfar;
    }
  }
  if (bestDiffOut) *bestDiffOut = bestDiff;
  return bestP;
}

/* Unified fine-stage refinement dispatcher across PYRAMID and low-rate ladder.
isAbove2x = (S >= 65536). */
IRAM_ATTR int __attribute__((noinline)) pyramidicRefineSkip3Winner(
    pyramidicStream stream, int frameOffset, int p2, int minPeriod, int maxPeriod,
    unsigned long *bestDiffOut) {
  int isAbove2x = PYRAMIDIC_IS_GE2X_HANDLING(stream->effectiveSpeedQ15);
  int gs = stream->gridSnapSkip;
  int skipRatio = stream->skipRatioQ8;
  uint32_t invMagic = stream->gridSnapInvMagic;
  if (stream->numChannels == 1) {
    return swRefineMaskedCoreMonoP0(stream, frameOffset, p2, minPeriod,
                                    maxPeriod, isAbove2x, gs, skipRatio,
                                    invMagic, bestDiffOut);
  }
  return swRefineMaskedCoreStereoP0(stream, frameOffset, p2, minPeriod,
                                    maxPeriod, isAbove2x, gs, skipRatio,
                                    invMagic, bestDiffOut);
}

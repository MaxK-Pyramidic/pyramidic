/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic shared state utilities — ratio cache, setters, and input accounting
shared by the stereo and mono pipelines and the pyramid/generic pitch paths. */

#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Rationale: ratio cache computation, shared between the pyramid and generic
paths. Called by pyramidicSetSpeedQ15 and pyramidicSetPitchQ8 after recomputing
effectiveSpeedQ15. Precomputes the Q8 skip ratio (pitch-search window), the Q16
skip ratio (>=2.0x), and the Q16 fractional copy ratios with their remainder
kick thresholds, so handlers and window sizing need no per-period division.
Placed in PYRAMIDIC_COLD_SECTION to keep ratio division out of hot .flash.text. */
PYRAMIDIC_COLD_SECTION void pyramidicUpdateRatioCache(pyramidicStream stream) {
  int S = stream->effectiveSpeedQ15;
  int U = 32768; // Q15 unity (1.0x)
  int speedDelta = S - U;
  /* Clamp so (period * ratio >> 8) never overflows 32-bit. */
  int maxRatio = 2147483647 / stream->maxPeriod;

  if (S > U) {
    /* Speed-up: skipRatio for integer >= 2.0x (samples to skip per period);
    the Q16 pair for the fractional 1.0-2.0x copy sigma-delta. */
    stream->skipRatioQ8 = CLAMP((U << 8) / speedDelta, 0, maxRatio);
    /* (2*U-S) is negative when S > 2.0x; a negative signed left shift is
    undefined (C11 6.5.7). Guard: remSkipNum <= 0 zeroes the fractional fields
    (no fractional carry), matching the >=2.0x dispatch. */
    int remSkipNum = 2 * U - S;
    if (remSkipNum > 0) {
      /* Rationale: Q16 ratio with remainder and kick threshold; 65536 units =
      one sample, worst-case ratio 2,147,418,112 fits uint32. */
      uint64_t num = (uint64_t)(uint32_t)remSkipNum << 16;
      uint32_t den = (uint32_t)speedDelta;
      stream->remSkipRatioQ16 = (uint32_t)(num / den);
      stream->remSkipRatioRem = (uint32_t)(num % den);
      stream->remSkipCompThreshold = (uint64_t)den << 16;
    } else {
      stream->remSkipRatioQ16 = 0;
      stream->remSkipRatioRem = 0;
      stream->remSkipCompThreshold = 0;
    }
    stream->remInsertRatioQ16 = 0;
    stream->remInsertRatioRem = 0;
    stream->remInsertCompThreshold = 0;
  } else if (S < U) {
    speedDelta = U - S;
    /* Slow-down: Q16 pair for the fractional 0.5-1.0x copy sigma-delta;
    remInsNum <= 0 at <=0.5x zeroes it (exact insert path). */
    int remInsNum = 2 * S - U;
    if (remInsNum > 0) {
      /* Rationale: same Q16 ratio + remainder kick shape as speed-up;
      worst-case ratio 2,147,352,576 fits uint32. */
      uint64_t num = (uint64_t)(uint32_t)remInsNum << 16;
      uint32_t den = (uint32_t)speedDelta;
      stream->remInsertRatioQ16 = (uint32_t)(num / den);
      stream->remInsertRatioRem = (uint32_t)(num % den);
      stream->remInsertCompThreshold = (uint64_t)den << 16;
    } else {
      stream->remInsertRatioQ16 = 0;
      stream->remInsertRatioRem = 0;
      stream->remInsertCompThreshold = 0;
    }
    stream->skipRatioQ8 = 0;
    stream->remSkipRatioQ16 = 0;
    stream->remSkipRatioRem = 0;
    stream->remSkipCompThreshold = 0;
  } else {
    stream->skipRatioQ8 = 0;
    stream->remSkipRatioQ16 = 0;
    stream->remSkipRatioRem = 0;
    stream->remSkipCompThreshold = 0;
    stream->remInsertRatioQ16 = 0;
    stream->remInsertRatioRem = 0;
    stream->remInsertCompThreshold = 0;
  }
  /* Exact >2x skip ratio for every rate. The Q8 ratio above still feeds the
  pitch-search bounds; this one feeds only the >2x OLA at every rate (the Q8
  floor is up to 0.4% at 2.5x). num/den is the ratio in Q16, where 65536 units
  = one sample per period; the division remainder is kept so the handler can
  cancel it with a rare extra sample. At 2.0x the division is exact and the
  remainder is zero, so the branch stays bit-identical; the Q8 ratio remains
  the pitch-search window.
  S < 2.0x leaves all three zero (the fractional 1-2x path uses remSkipRatioQ16). */
  if (S >= 2 * U) {
    uint32_t den = (uint32_t)(S - U);
    uint32_t num = (uint32_t)U << 16;  // Rationale: Q16 ratio; 2^16 units = one sample.
    stream->skipRatioQ16 = num / den;
    stream->skipRatioRem = num % den;
    /* Rationale: one sample is 65536 Q16 units, so scaling the denominator by
    2^16 gives the kick threshold directly. */
    stream->skipCompThreshold = (uint64_t)den << 16;
  } else {
    stream->skipRatioQ16 = 0;
    stream->skipRatioRem = 0;
    stream->skipCompThreshold = 0;
  }
  stream->skipFractionQ16 = 0;
  stream->skipCompAcc = 0;
  stream->remSkipCompAcc = 0;
  stream->remInsertCompAcc = 0;
  /* Rationale: a ratio change invalidates the cached pitch. */
  stream->searchGen++;
}

/* Rationale: shared cold pipeline-reset helper used by allocate, flush, and
slow/fast transitions. */
PYRAMIDIC_COLD_SECTION void pyramidicResetPipelineState(pyramidicStream stream) {
  stream->circularHead = 0;
  stream->monoFilledCount = 0;
  stream->gridSnapResidueQ0 = 0;
  stream->slowInsertResidue = 0;
  stream->grid3AdvanceResidue = 0;
  stream->copyGridResidueQ16 = 0;
  stream->gridAdvanceResidue = 0;
  stream->advanceIsExact = 0;
  stream->slowSearchActive = 0;
  stream->outputPhaseErrorQ16 = 0;
  stream->remainingInputToCopy = 0;
  stream->skipFractionQ16 = 0;
  stream->skipCompAcc = 0;
  stream->remSkipCompAcc = 0;
  stream->remInsertCompAcc = 0;
  stream->pyrAbsConsumed = 0;
  stream->pyrIncrValid = 0;
  stream->pyrIncrHead = 0;
  stream->pyrIncrAbsStart = 0;
}

/* Rationale: speed setter (Q15). Clamps, recomputes
effectiveSpeedQ15 = ((speed * pitchInvQ8) + 128) >> 8 in int64_t (Q15), and
refreshes the ratio cache. Placed in PYRAMIDIC_COLD_SECTION to keep speed setup
out of hot .flash.text. */
PYRAMIDIC_COLD_SECTION void pyramidicSetSpeedQ15(pyramidicStream stream, int speed) {
  stream->speed = CLAMP(speed, PYRAMIDIC_MIN_SPEED_Q15, PYRAMIDIC_MAX_SPEED_Q15);
  stream->effectiveSpeedQ15 = ((int64_t)stream->speed * stream->pitchInvQ8 + 128) >> 8;
  pyramidicUpdateRatioCache(stream);
  /* A speed change invalidates the fractional insert/copy accounting: the ratio
  denominators changed, and a pending copy count belongs to the old ratio. */
  stream->slowInsertResidue = 0;
  stream->outputPhaseErrorQ16 = 0;
  stream->copyGridResidueQ16 = 0;
  stream->remainingInputToCopy = 0;
  stream->remSkipCompAcc = 0;
  stream->remInsertCompAcc = 0;
}

/* Rationale: pitch setter (Q8). v1 does not provide pitch shifting yet (the
resampler was evicted; re-introduction is an open question with no promise). A
non-unity request is clamped to unity, an honest no-op; because pitchInvQ8 stays
256 (Q8 unity), effectiveSpeedQ15 = (speed * 256 + 128) >> 8 = speed. The cache
refresh and residue resets still run, so the call is not a strict no-op. Placed
in PYRAMIDIC_COLD_SECTION to keep pitch setup out of hot .flash.text. */
PYRAMIDIC_COLD_SECTION void pyramidicSetPitchQ8(pyramidicStream stream, int pitchQ8) {
  (void)pitchQ8;  // v1: request ignored by contract decision (see above).
  stream->pitchQ8 = 256;
  stream->pitchInvQ8 = 256;
  stream->effectiveSpeedQ15 = ((int64_t)stream->speed * stream->pitchInvQ8 + 128) >> 8;
  pyramidicUpdateRatioCache(stream);
  /* Effective ratio cannot change here (pitch is forced to unity); the cache
  refresh still runs, and the fractional accounting is reset as in the speed
  setter. */
  stream->slowInsertResidue = 0;
  stream->outputPhaseErrorQ16 = 0;
  stream->copyGridResidueQ16 = 0;
  stream->remainingInputToCopy = 0;
  stream->remSkipCompAcc = 0;
  stream->remInsertCompAcc = 0;
}

/* Rationale: read-only speed contract. The floor returns the single-sourced
unified floor PYRAMIDIC_MIN_SPEED (0.1x), shared by the core, PC, and element
so it cannot drift from the clamp map; the upstream reference floor (0.05x)
is kept as a reference value, not the released floor. The ceiling returns
PYRAMIDIC_MAX_SPEED (64x); the upstream PYRAMIDIC_UPSTREAM_MAX_SPEED (20x)
is the reference, not the release cap. Callers (element wrapper, app policy)
query these getters instead of restating the numbers, so a future range change
has one home. */
float pyramidicGetMinSpeed(void) {
  return PYRAMIDIC_MIN_SPEED;
}

float pyramidicGetMaxSpeed(void) {
  return PYRAMIDIC_MAX_SPEED;
}

/* Rationale: Q15/Q8 read/write accessors backing the float bridges in
pyramidic_internal.h and the public API. */
PYRAMIDIC_COLD_SECTION int pyramidicGetSpeedQ15(pyramidicStream stream) { return stream->speed; }

PYRAMIDIC_COLD_SECTION int pyramidicGetPitchQ8(pyramidicStream stream) { return stream->pitchQ8; }

PYRAMIDIC_COLD_SECTION int pyramidicGetVolumeQ15(pyramidicStream stream) { return stream->volume; }

PYRAMIDIC_COLD_SECTION void pyramidicSetVolumeQ15(pyramidicStream stream, int volume) {
  stream->volume = CLAMP(volume, PYRAMIDIC_MIN_VOLUME_SETTING_Q15, PYRAMIDIC_MAX_VOLUME_SETTING_Q15);
}

/* Rationale: quality setter; the bench is its precise in-tree caller. v1
documents quality as a no-op (default 0); the setter normalizes any nonzero
request to 1 and keeps the field for the public API shape. */
PYRAMIDIC_COLD_SECTION void pyramidicSetQuality(pyramidicStream stream, int quality) {
  stream->quality = quality != 0? 1 : 0;
}

/* Consumes input from the head. Rationale: input consumption is a page-head
advance, shared by the pyramid and generic paths. The clamp is defense in
depth: a handler advance can exceed maxRequired by up to the gs grid-snap
residue, and where advance fits it is a pass-through. Handler exits already
cap non-exact advances at the filled window, so this should not fire; it stays
as free insurance outside the inner loops. */
IRAM_ATTR void pyramidicRemoveInputSamples(pyramidicStream stream, int position) {
  if (position > stream->numInputSamples) position = stream->numInputSamples;
  if (position <= 0) return;
  /* Rationale: consume is a page-head advance, not a memmove; the DSP and the
  storage share one ring, so no contiguous input buffer needs compaction. */
  pyramidicInputPagesConsume(stream, position);
  stream->numInputSamples -= position;
  /* Absolute paged-input anchor for the incremental ring: the search window's
  absolute start is pyrAbsConsumed + frameOffset. */
  stream->pyrAbsConsumed += (uint64_t)position;
}

/* pyramidicUpdateNumInputSamples — accounts the queued input frame count only,
which pyramidicInputBacklog() returns. */
IRAM_ATTR void pyramidicUpdateNumInputSamples(pyramidicStream stream, int numSamples) {
  stream->numInputSamples += numSamples;
}

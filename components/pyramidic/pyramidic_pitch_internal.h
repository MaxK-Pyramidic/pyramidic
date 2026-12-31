/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic core — pitch engine cross-TU declarations, shared by the dispatcher,
pyramid, refine, and generic TUs. Each symbol has one definition; the entry point
pyramidicFindPitchPeriod is declared in pyramidic_shared.h. */

#ifndef PYRAMIDIC_PITCH_INTERNAL_H
#define PYRAMIDIC_PITCH_INTERNAL_H

#include <stdint.h>
#include "pyramidic_internal.h"

int pyramidicFindPitchPeriodInRangeMono(short* samples, int minPeriod, int maxPeriod,
                               int* retMinDiff5);
int pyramidicFindPitchPeriodPyramid(pyramidicStream stream, int frameOffset,
                           int minPeriod, int maxPeriod, int maxRequired);
int pyramidicFindPitchPeriodFineOnly(pyramidicStream stream);
int pyramidicFindPitchPeriodStereoGeneric(pyramidicStream stream, int frameOffset);
/* Rationale: unified single fine-stage refinement dispatcher across pyramid and
generic paths; eliminates the duplicate refinement facade while retaining IRAM
speed for 22k-96k. */
int pyramidicRefineSkip3Winner(pyramidicStream stream, int frameOffset, int p2,
                      int minPeriod, int maxPeriod,
                      unsigned long* bestDiffOut);

#endif

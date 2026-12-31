/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef PYRAMIDIC_SHARED_H
#define PYRAMIDIC_SHARED_H

#include "pyramidic_internal.h"

/* Shared utilities (path-agnostic, defined in pyramidic_state.c).
Rationale: a subset of symbols (pyramidicRemoveInputSamples and
pyramidicInputPages*) is also declared in pyramidic_internal.h so external
single-header consumers such as the ADF element do not need this header. */
void pyramidicUpdateRatioCache(pyramidicStream stream);
void pyramidicResetPipelineState(pyramidicStream stream);
void pyramidicSetSpeedQ15(pyramidicStream stream, int speed);
void pyramidicSetPitchQ8(pyramidicStream stream, int pitchQ8);
/* Consumes input frames. */
void pyramidicRemoveInputSamples(pyramidicStream stream, int position);
/* Accounts newly queued input frames. */
void pyramidicUpdateNumInputSamples(pyramidicStream stream, int numSamples);

/* Pitch engine (defined in pyramidic_pitch.c; called by pyramidic_orchestrator.c). */
/* Pitch period search entry. */
int pyramidicFindPitchPeriod(pyramidicStream stream, int frameOffset, int preferNewPeriod);

/* Paged core input (pyramidic_input_pages.c). pyramidicInputRun is defined in
pyramidic_internal.h for shared access. */
int pyramidicInputPagesEnsureCapacity(pyramidicStream stream, int needFrames);
int pyramidicInputPagesAppend(pyramidicStream stream, const short* samples, int numSamples);
/* Zero-copy feed: view the tail page's free run, then commit the frames actually
read into it. */
int pyramidicInputPagesWriteView(pyramidicStream stream, int maxFrames, short** ptr, int* frames);
int pyramidicInputPagesCommit(pyramidicStream stream, int frames);
void pyramidicInputPagesSeek(pyramidicStream stream, int frameOffset, pyramidicInputRun* run);
void pyramidicInputPagesAdvance(pyramidicInputRun* run, int frames);
void pyramidicInputPagesReadRun(pyramidicInputRun* run, short* dst, int numSamples);
void pyramidicInputPagesCopyTo(pyramidicStream stream, int frameOffset, short* dst, int numSamples);
void pyramidicInputPagesConsume(pyramidicStream stream, int numSamples);
void pyramidicInputPagesReset(pyramidicStream stream);
void pyramidicInputPageListFree(struct pyramidicInputPage* p);

/* Output paging (defined in pyramidic_output_pages.c). */
void pyramidicOutputPageListFree(struct pyramidicOutputPage* p);
void pyramidicOutputTruncate(pyramidicStream stream, int newPending);
int pyramidicOutputPagesEnsureCapacity(pyramidicStream stream, int numSamples);

/* Unified PSOLA orchestrator (defined in pyramidic_orchestrator.c). */
/* Speed-change entry; unified PSOLA entry. */
int pyramidicChangeSpeed(pyramidicStream stream);

/* Hanning OLA crossfade kernels over paged input (defined in pyramidic_ola.c). */
void pyramidicOverlapAddStereoPages(pyramidicStream stream, int downOffset, int upOffset,
                           int numSamples, uint32_t step_inc);
void pyramidicOverlapAddMonoPages(pyramidicStream stream, int downOffset, int upOffset,
                         int numSamples, uint32_t step_inc);

/* Unified low-rate (<22.05 kHz) decimation ring fill (defined in pyramidic_decimate.c). */
void pyramidicFillDoubleCircularSkipN(pyramidicStream stream, int srcFrameOffset,
                             int startIdx, int count, int circularHead);

#endif

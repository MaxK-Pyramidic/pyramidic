/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic Hanning overlap-add (OLA) crossfade kernels for both stereo and
mono channels. All loops share the 16-bit rounded pyramidicHanningWeight()
helper. Stereo hot leaf stays IRAM-resident (and inlines into
pyramidicOverlapAddStereoPages to preserve the Xtensa LX6 / GCC zero-overhead
hardware loop); mono leaf and the merged non-unity overlapAddScaled() helper live in
PYRAMIDIC_COLD_SECTION. pyramidicProcessStreamInput() lives in pyramidic_entry.c; the per-frame
PSOLA orchestrator pyramidicChangeSpeed() lives in pyramidic_orchestrator.c. */

#include <string.h>
#include <stdint.h>
#include "pyramidic_internal.h"
#include "pyramidic_shared.h"

/* Unified cold non-unity-volume OLA crossfade (mono and stereo). Q15 API
volume is converted once to Q12 (4096 = 1.0x; 16x cap = 65536). Post-crossfade
samples fit int16 (<= 2^15), so 32767*65536 fits int32 and -32768*65536 is
exact INT_MIN. */
static PYRAMIDIC_COLD_SECTION void overlapAddScaled(
    int numSamples, uint32_t step_inc, uint32_t phase0,
    short *out, const short *rampDown, const short *rampUp,
    int volume, int channels) {
  int vol12 = (volume + 4) >> 3;
  if (vol12 > 65536) vol12 = 65536;
  uint32_t phase = phase0;
  for (int t = 0; t < numSamples; t++) {
    int wDown = pyramidicHanningWeight(phase);
    int wUp = 32768 - wDown;
    phase += step_inc;
    for (int c = 0; c < channels; c++) {
      int d = (int)rampDown[t * channels + c];
      int u = (int)rampUp[t * channels + c];
      int o = (d * wDown + u * wUp + 16384) >> 15;
      o = (o * vol12 + 2048) >> 12;
      if (o > 32767) o = 32767;
      else if (o < -32768) o = -32768;
      out[t * channels + c] = (int16_t)o;
    }
  }
}

/* Hot stereo OLA leaf: IRAM-resident and intentionally NOT noinline so it
inlines into pyramidicOverlapAddStereoPages() directly below (preserving the
Xtensa LX6 / GCC zero-overhead hardware loop). */
static IRAM_ATTR void __attribute__((aligned(32))) overlapAddStereo(
    int numSamples, uint32_t step_inc, uint32_t phase0,
    short *out, const short *rampDown, const short *rampUp, int volume) {
  if (volume == 32768) {
    const u32_alias *d = (const u32_alias *)rampDown;
    const u32_alias *u = (const u32_alias *)rampUp;
    u32_alias *o = (u32_alias *)out;
    int n = numSamples;
    uint32_t phase = phase0;
    while (n--) {
      uint32_t lr_d = *d++;
      uint32_t lr_u = *u++;
      uint32_t raw = phase;
      phase += step_inc;
      int wDown = pyramidicHanningWeight(raw);
      int wUp = 32768 - wDown;

      int dL = (int)(int16_t)(lr_d & 0xFFFF);
      int dR = (int)(int16_t)(lr_d >> 16);
      int uL = (int)(int16_t)(lr_u & 0xFFFF);
      int uR = (int)(int16_t)(lr_u >> 16);

      int oL = (dL * wDown + uL * wUp + 16384) >> 15;
      int oR = (dR * wDown + uR * wUp + 16384) >> 15;
      *o++ = (uint32_t)(uint16_t)oL | ((uint32_t)(uint16_t)oR << 16);
    }
  } else {
    overlapAddScaled(numSamples, step_inc, phase0, out, rampDown, rampUp, volume, 2);
  }
}

/* Stereo OLA over the input page ring (5 register-passed args, zero
stack-passed arguments). Writes to the current output page at outputWriteOff
with phase starting at 0; phase advances continuously across input page runs. */
IRAM_ATTR void pyramidicOverlapAddStereoPages(pyramidicStream stream, int downOffset, int upOffset,
                                     int numSamples, uint32_t step_inc) {
  pyramidicInputRun d, u;
  int done = 0;
  short *out = stream->outputBuffer + stream->outputWriteOff * 2;
  int volume = stream->volume;
  if (numSamples <= 0) return;
  pyramidicInputPagesSeek(stream, downOffset, &d);
  pyramidicInputPagesSeek(stream, upOffset, &u);
  while (done < numSamples) {
    int nd = 0, nu = 0;
    const short *dp = pyramidicInputPagesPeek(&d, &nd);
    const short *up = pyramidicInputPagesPeek(&u, &nu);
    int n = (nd < nu) ? nd : nu;
    if (n > numSamples - done) n = numSamples - done;
    if (n <= 0) {
      memset(out + done * 2, 0, (size_t)(numSamples - done) * 2 * sizeof(short));
      break;
    }
    overlapAddStereo(n, step_inc, (uint32_t)done * step_inc,
                     out + done * 2, dp, up, volume);
    pyramidicInputPagesAdvance(&d, n);
    pyramidicInputPagesAdvance(&u, n);
    done += n;
  }
}

/* Mono OLA crossfade leaf (PYRAMIDIC_COLD_SECTION): shares 16-bit rounded
pyramidicHanningWeight() with stereo. */
static PYRAMIDIC_COLD_SECTION void overlapAddMono(
    int numSamples, uint32_t step_inc, uint32_t phase0,
    short *out, const short *rampDown, const short *rampUp, int volume) {
  if (volume == 32768) {
    const int16_t *d = (const int16_t *)rampDown;
    const int16_t *u = (const int16_t *)rampUp;
    int16_t *o = (int16_t *)out;
    uint32_t phase = phase0;
    for (int i = 0; i < numSamples; i++) {
      int wDown = pyramidicHanningWeight(phase);
      int wUp = 32768 - wDown;
      int result = (int)d[i] * wDown + (int)u[i] * wUp;
      o[i] = (int16_t)((result + 16384) >> 15);
      phase += step_inc;
    }
  } else {
    overlapAddScaled(numSamples, step_inc, phase0, out, rampDown, rampUp, volume, 1);
  }
}

/* Mono OLA over the input page ring (5 args: matches pyramidicOverlapAddStereoPages). */
PYRAMIDIC_COLD_SECTION void pyramidicOverlapAddMonoPages(pyramidicStream stream, int downOffset, int upOffset,
                                                int numSamples, uint32_t step_inc) {
  pyramidicInputRun d, u;
  int done = 0;
  short *out = stream->outputBuffer + stream->outputWriteOff;
  int volume = stream->volume;
  if (numSamples <= 0) return;
  pyramidicInputPagesSeek(stream, downOffset, &d);
  pyramidicInputPagesSeek(stream, upOffset, &u);
  while (done < numSamples) {
    int nd = 0, nu = 0;
    const short *dp = pyramidicInputPagesPeek(&d, &nd);
    const short *up = pyramidicInputPagesPeek(&u, &nu);
    int n = (nd < nu) ? nd : nu;
    if (n > numSamples - done) n = numSamples - done;
    if (n <= 0) {
      memset(out + done, 0, (size_t)(numSamples - done) * sizeof(short));
      break;
    }
    overlapAddMono(n, step_inc, (uint32_t)done * step_inc,
                   out + done, dp, up, volume);
    pyramidicInputPagesAdvance(&d, n);
    pyramidicInputPagesAdvance(&u, n);
    done += n;
  }
}

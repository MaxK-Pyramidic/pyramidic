/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef MICROAPP_MEDIA_H
#define MICROAPP_MEDIA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MICROAPP_CODEC_OPUS = 0,
    MICROAPP_CODEC_AAC,
} microapp_codec_t;

typedef struct {
    const char *name;
    microapp_codec_t codec;
    int nominal_rate;
    /* Rate handed to the DSP element. Opus always decodes at 48 kHz; AAC
     * decodes at its nominal rate. The actual rate is confirmed from the
     * decoder's AEL_MSG_CMD_REPORT_MUSIC_INFO event at run time. */
    int dsp_rate;
    /* Expected decoded channel count, used to configure the DSP element
     * BEFORE the run (the stream cannot change channels after open). The
     * music-info event verifies it at run time and warns on mismatch. */
    int decoded_channels;
    const char *uri;
    /* Decoded input length in seconds at the nominal rate (measured once per
     * asset by decode-back; stable per file). Lets the beat show
     * played/total without knowing the future: total output at a target is
     * input_seconds * nominal_rate / target / dsp_rate. */
    float input_seconds;
    const uint8_t *data;
    size_t size;
} microapp_flavour_t;

const microapp_flavour_t *microapp_media_selected(void);
const char *microapp_codec_name(microapp_codec_t codec);
/* Stable path IDs for machine output: pyramid, fine_only, pyr2, pyr3, pyr4.
 * Shared by the build-time report and the run-time beat so both agree. */
const char *microapp_path_id(int rate);
/* Human path names for the boot fingerprint and documentation. */
const char *microapp_path_name(int rate);

#ifdef __cplusplus
}
#endif

#endif

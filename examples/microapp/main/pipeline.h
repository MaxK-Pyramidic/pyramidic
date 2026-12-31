/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef MICROAPP_PIPELINE_H
#define MICROAPP_PIPELINE_H

#include <stdbool.h>

#include "audio_element.h"
#include "audio_event_iface.h"
#include "audio_pipeline.h"
#include "embed_flash_stream.h"
#include "esp_err.h"

#include "media.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MICROAPP_ELEMENT_PYRAMIDIC = 0,
    MICROAPP_ELEMENT_ADF_REF,
} microapp_element_t;

typedef struct {
    audio_pipeline_handle_t pipeline;
    audio_element_handle_t source;
    audio_element_handle_t decoder;
    audio_element_handle_t element;
    audio_element_handle_t sink;
    audio_event_iface_handle_t events;

    microapp_element_t element_kind;
    microapp_codec_t codec;
    int dsp_rate;
    int channels;
    /* Nominal rate + decoded input length: the beat's played/total needs the
     * total output at target, which is input_seconds * nominal / target /
     * dsp_rate. Set at build from the flavour table. */
    int nominal_rate;
    float input_seconds;

    embed_item_info_t embed_info;
    bool music_info_seen;
    int decoded_rate;
    int decoded_channels;
    int decoded_bits;
    bool element_error;
} microapp_pipeline_t;

const char *microapp_element_name(microapp_element_t element);
/* Display tags for humans: Pyramidic vs ADF audio_sonic, OPUS vs AAC. Front position
 * carries the highlight; machine lines keep the lowercase
 * microapp_element_name/microapp_codec_name spellings. */
const char *microapp_element_tag(microapp_element_t element);
const char *microapp_codec_tag(microapp_codec_t codec);

/* Rationale: end-of-run trace prints the flash driver's runtime read mode
 * (esp_flash_default_chip->read_mode) plus the Kconfig frequency, so a log
 * carries the mode the image actually ran under. The BEAT line uses the same
 * runtime mode helper (uppercase); the machine line uses the lowercase id.
 * Frequency has no public runtime getter; it stays Kconfig-labelled. */
const char *microapp_flash_mode_name(void);
const char *microapp_flash_mode_id(void);
const char *microapp_flash_freq_name(void);
int microapp_flash_freq_mhz(void);

/* Rationale: the ring policy is codec-keyed (both codecs default to 4/8/8 in
 * Kconfig). Expose the same selection the pipeline uses so the boot
 * fingerprint cannot drift from the build. */
typedef struct {
    int source;
    int decoder;
    int element;
} microapp_ring_sizes_t;

microapp_ring_sizes_t microapp_pipeline_ring_sizes(microapp_codec_t codec);

/* Rationale: build is separate from start so the app can verify wiring and
 * configure the decoder-driven element before any task runs. */
esp_err_t microapp_pipeline_build(microapp_pipeline_t *p,
                                  const microapp_flavour_t *flavour,
                                  microapp_element_t element, float speed);
esp_err_t microapp_pipeline_start(microapp_pipeline_t *p);
void microapp_pipeline_pump(microapp_pipeline_t *p);
/* One user-readable playback line: played/total, asked/got, buffers, heap.
 * Plain app voice. Element and codec ride every beat as Pyramidic/ADF audio_sonic + OPUS/AAC
 * so the A/B side is visible at a glance. */
void microapp_pipeline_log_progress(microapp_pipeline_t *p, float target,
                                    float cur_rtf, uint32_t sink_max,
                                    uint32_t sink_start);
void microapp_pipeline_stop_destroy(microapp_pipeline_t *p);

#ifdef __cplusplus
}
#endif

#endif

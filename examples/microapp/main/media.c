/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#include "media.h"

#include "sdkconfig.h"
#include "pyramidic_internal.h"

#include <stdint.h>

/* Rationale: the element's channel count must match the decoded asset, and
 * the stream cannot change channels after open — so each flavour states its
 * expectation here and the run-time music-info event verifies it (WARNING on
 * mismatch). Opus assets are 48 kbps default application (Hybrid);
 * AAC assets are 128 kbps LC ADTS target. Sixteen published flavours derive
 * from Bill Cox's talking.wav or the LibriVox 90 s excerpt. input_seconds
 * come from the assets README decode-back lengths — stable per staged file. */
#if CONFIG_MICROAPP_FLAVOUR_OPUS_48K_STEREO
/* Rationale: the default shipped flavour. The stereo path uses an in-tree
 * asset derived purely from talking.wav (dual-mono, 48 kHz, libopus 48k
 * stereo default application); the channel count is confirmed by decode-back. */
#include "media/audio_data_opus_48k_stereo.h"
#define MICROAPP_SELECTED_NAME "opus_48k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_OPUS
#define MICROAPP_SELECTED_NOMINAL 48000
#define MICROAPP_SELECTED_DSP 48000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.opus"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.19f
#define MICROAPP_SELECTED_DATA audio_data_opus_48k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_opus_48k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_OPUS_LONG_48K_STEREO
/* Rationale: 90 s LibriVox male-speech excerpt (dual-mono, 48 kHz, libopus
 * 48k stereo default application = Hybrid). Longer than the 23 s talking
 * assets so the 5 s window is valid below ~14x; at the top of the search the asset-fit
 * rule plays it fully (90 s / 20x = 4.5 s output < 6.25 s floor). */
#include "media/audio_data_opus_long_48k_stereo.h"
#define MICROAPP_SELECTED_NAME "opus_long_48k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_OPUS
#define MICROAPP_SELECTED_NOMINAL 48000
#define MICROAPP_SELECTED_DSP 48000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.opus"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.01f
#define MICROAPP_SELECTED_DATA audio_data_opus_long_48k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_opus_long_48k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_OPUS_LONG_48K_MONO
/* Rationale: mono counterpart of the long stereo flavour (same source and
 * 48 kbps Hybrid recipe); exercises the mono DSP path on a long asset. */
#include "media/audio_data_opus_long_48k_mono.h"
#define MICROAPP_SELECTED_NAME "opus_long_48k_mono"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_OPUS
#define MICROAPP_SELECTED_NOMINAL 48000
#define MICROAPP_SELECTED_DSP 48000
#define MICROAPP_SELECTED_CH 1
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.opus"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.01f
#define MICROAPP_SELECTED_DATA audio_data_opus_long_48k_mono
#define MICROAPP_SELECTED_SIZE audio_data_opus_long_48k_mono_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_8K_STEREO
#include "media/audio_data_aac_8k_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_8k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 8000
#define MICROAPP_SELECTED_DSP 8000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.42f
#define MICROAPP_SELECTED_DATA audio_data_aac_8k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_8k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_16K_STEREO
#include "media/audio_data_aac_16k_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_16k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 16000
#define MICROAPP_SELECTED_DSP 16000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.30f
#define MICROAPP_SELECTED_DATA audio_data_aac_16k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_16k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_22K05_STEREO
#include "media/audio_data_aac_22k05_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_22k05_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 22050
#define MICROAPP_SELECTED_DSP 22050
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.27f
#define MICROAPP_SELECTED_DATA audio_data_aac_22k05_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_22k05_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_44K1_STEREO
#include "media/audio_data_aac_44k1_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_44k1_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 44100
#define MICROAPP_SELECTED_DSP 44100
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.22f
#define MICROAPP_SELECTED_DATA audio_data_aac_44k1_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_44k1_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_88K2_STEREO
#include "media/audio_data_aac_88k2_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_88k2_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 88200
#define MICROAPP_SELECTED_DSP 88200
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.208f
#define MICROAPP_SELECTED_DATA audio_data_aac_88k2_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_88k2_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_96K_STEREO
#include "media/audio_data_aac_96k_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_96k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 96000
#define MICROAPP_SELECTED_DSP 96000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 23.211f
#define MICROAPP_SELECTED_DATA audio_data_aac_96k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_96k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_8K_STEREO
#include "media/audio_data_aac_long_8k_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_long_8k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 8000
#define MICROAPP_SELECTED_DSP 8000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.24f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_8k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_8k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_16K_STEREO
#include "media/audio_data_aac_long_16k_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_long_16k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 16000
#define MICROAPP_SELECTED_DSP 16000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.11f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_16k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_16k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_22K05_STEREO
#include "media/audio_data_aac_long_22k05_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_long_22k05_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 22050
#define MICROAPP_SELECTED_DSP 22050
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.05f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_22k05_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_22k05_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_44K1_STEREO
#include "media/audio_data_aac_long_44k1_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_long_44k1_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 44100
#define MICROAPP_SELECTED_DSP 44100
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.02f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_44k1_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_44k1_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_88K2_STEREO
#include "media/audio_data_aac_long_88k2_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_long_88k2_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 88200
#define MICROAPP_SELECTED_DSP 88200
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.01f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_88k2_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_88k2_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_96K_STEREO
#include "media/audio_data_aac_long_96k_stereo.h"
#define MICROAPP_SELECTED_NAME "aac_long_96k_stereo"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 96000
#define MICROAPP_SELECTED_DSP 96000
#define MICROAPP_SELECTED_CH 2
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.02f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_96k_stereo
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_96k_stereo_size
#elif CONFIG_MICROAPP_FLAVOUR_AAC_LONG_44K1_MONO
#include "media/audio_data_aac_long_44k1_mono.h"
#define MICROAPP_SELECTED_NAME "aac_long_44k1_mono"
#define MICROAPP_SELECTED_CODEC MICROAPP_CODEC_AAC
#define MICROAPP_SELECTED_NOMINAL 44100
#define MICROAPP_SELECTED_DSP 44100
#define MICROAPP_SELECTED_CH 1
#define MICROAPP_SELECTED_URI "embed://tone/0_audio.aac"
#define MICROAPP_SELECTED_INPUT_SECONDS 90.02f
#define MICROAPP_SELECTED_DATA audio_data_aac_long_44k1_mono
#define MICROAPP_SELECTED_SIZE audio_data_aac_long_44k1_mono_size
#else
#error "Select exactly one MICROAPP_FLAVOUR_* in menuconfig"
#endif

static const microapp_flavour_t s_flavour = {
    .name = MICROAPP_SELECTED_NAME,
    .codec = MICROAPP_SELECTED_CODEC,
    .nominal_rate = MICROAPP_SELECTED_NOMINAL,
    .dsp_rate = MICROAPP_SELECTED_DSP,
    .decoded_channels = MICROAPP_SELECTED_CH,
    .uri = MICROAPP_SELECTED_URI,
    .input_seconds = MICROAPP_SELECTED_INPUT_SECONDS,
    .data = MICROAPP_SELECTED_DATA,
    .size = MICROAPP_SELECTED_SIZE,
};

const microapp_flavour_t *microapp_media_selected(void)
{
    return &s_flavour;
}

const char *microapp_codec_name(microapp_codec_t codec)
{
    return codec == MICROAPP_CODEC_OPUS ? "opus" : "aac";
}

const char *microapp_path_id(int rate)
{
    /* Rationale: the stable IDs come from the same switch the DSP search uses,
     * so the label cannot drift from reality. Every pyramid-rate (>=22.05 kHz)
     * input takes the single unified PYRAMID band. */
    switch (pyramidicSearchBand(rate)) {
        case PYRAMIDIC_SEARCH_PYRAMID:
            return "pyramid";
        case PYRAMIDIC_SEARCH_FINE_ONLY:
            return "fine_only";
        case PYRAMIDIC_SEARCH_PYR2:
            return "pyr2";
        case PYRAMIDIC_SEARCH_PYR3:
            return "pyr3";
        case PYRAMIDIC_SEARCH_PYR4:
        default:
            return "pyr4";
    }
}

const char *microapp_path_name(int rate)
{
    switch (pyramidicSearchBand(rate)) {
        case PYRAMIDIC_SEARCH_PYRAMID:
            return "pyramid [C=3k unified]";
        case PYRAMIDIC_SEARCH_FINE_ONLY:
            return "fine-only";
        case PYRAMIDIC_SEARCH_PYR2:
            return "lower pyramid [2-fine]";
        case PYRAMIDIC_SEARCH_PYR3:
            return "lower pyramid [3-2-fine]";
        case PYRAMIDIC_SEARCH_PYR4:
        default:
            return "lower pyramid [4-2-fine]";
    }
}

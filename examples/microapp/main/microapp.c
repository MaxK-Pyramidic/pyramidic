/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic public micro-app: one firmware, menuconfig-selected flavour, public
 * ADF pipeline (embedded compressed asset -> Opus/AAC -> Pyramidic or ADF audio_sonic ->
 * PCM5102A I2S), and the published bench as the instrument. */
#include <stdio.h>

#include "board_pins_config.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "pyramidic_bench.h"

#include "measure.h"
#include "media.h"
#include "pipeline.h"

static const char *TAG = "MICROAPP";

#if !CONFIG_MICROAPP_MODE_AB
static microapp_element_t selected_element(void)
{
#if CONFIG_MICROAPP_ELEMENT_ADF_REF
    return MICROAPP_ELEMENT_ADF_REF;
#else
    return MICROAPP_ELEMENT_PYRAMIDIC;
#endif
}
#endif

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_WARN);
    esp_log_level_set(TAG, ESP_LOG_INFO);
    esp_log_level_set("MICROAPP_PIPE", ESP_LOG_INFO);
    esp_log_level_set("MICROAPP_MEASURE", ESP_LOG_INFO);
    esp_log_level_set("PYRAMIDIC_BENCH", ESP_LOG_INFO);
    esp_log_level_set("PYRAMIDIC_EL", ESP_LOG_INFO);

    const microapp_flavour_t *flavour = microapp_media_selected();

#ifdef CONFIG_MICROAPP_HEARTBEAT
    pyramidic_bench_heartbeat_init(true, 1000);
#else
    pyramidic_bench_heartbeat_init(false, 1000);
#endif

    /* Rationale: a board owner should see at a glance what will play,
     * through what, and what the board has free — before the run starts.
     * One fingerprint line carries the whole build/config identity so a log
     * paste can be attributed without inference. */
    board_i2s_pin_t pins = {0};
    (void)get_i2s_pins(0, &pins);
    microapp_ring_sizes_t rings =
        microapp_pipeline_ring_sizes(flavour->codec);
    ESP_LOGI(TAG, "Pyramidic micro-app build=%s", microapp_build_sha8());
    ESP_LOGI(TAG,
             "fingerprint: mode=%s element=%s flavour=%s codec=%s nominal=%d "
             "dsp=%d path=%s form=%s OPUS_IRAM=%d sink=pcm5102a "
             "pins=%d/%d/%d xsmt=%d start=%.1f max=%.1f tol=%.1f "
             "PAGE=%dB FRAMES=%d RESERVE=%d FEED_MODE=%d WAIT=%dms "
             "OUT_HALF_W=%d OUT_START=%d "
             "rings=%d/%d/%d heap=%uK",
#if CONFIG_MICROAPP_MODE_AB
             "ab",
             "both",
#else
             "single",
             microapp_element_name(selected_element()),
#endif
             flavour->name, microapp_codec_name(flavour->codec),
             flavour->nominal_rate, flavour->dsp_rate,
             microapp_path_id(flavour->dsp_rate),
             "unified-pyramid",
#if CONFIG_MICROAPP_OPUS_HOT_IRAM
             1,
#else
             0,
#endif
             pins.bck_io_num, pins.ws_io_num, pins.data_out_num,
             CONFIG_MICROAPP_PCM5102_XSMT_GPIO,
             (float)CONFIG_MICROAPP_START_SPEED / 10.0f,
             (float)CONFIG_MICROAPP_MAX_SPEED / 10.0f,
             (float)CONFIG_MICROAPP_TOLERANCE_PCT / 10.0f,
             PYRAMIDIC_INPUT_PAGE_BYTES,
             PYRAMIDIC_INPUT_PAGE_BYTES / (flavour->decoded_channels * 2),
             PYRAMIDIC_INPUT_RESERVE_PAGES,
             PYRAMIDIC_ELEMENT_FEED_MODE, PYRAMIDIC_ELEMENT_FEED_WAIT_MS,
             PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS,
             PYRAMIDIC_OUT_START_PAGES,
             rings.source, rings.decoder, rings.element,
             (unsigned)(esp_get_free_heap_size() / 1024u));

    /* Rationale: the element owns the speed contract; the app owns only the
     * search policy. Print both so a log can separate a legal probe from a
     * client mistake without reading Kconfig. */
    ESP_LOGI(TAG, "speed contract: element min=%.1fx max=%.1fx, "
                  "search policy start=%.1fx max=%.1fx",
             pyramidic_element_get_min_speed(),
             pyramidic_element_get_max_speed(),
             (float)CONFIG_MICROAPP_START_SPEED / 10.0f,
             (float)CONFIG_MICROAPP_MAX_SPEED / 10.0f);

#if CONFIG_MICROAPP_MODE_AB
    microapp_measure_ab(flavour);
#else
    microapp_measure_single(flavour, selected_element());
#endif

    ESP_LOGI(TAG, "MICROAPP_DONE");
    vTaskDelay(portMAX_DELAY);
}

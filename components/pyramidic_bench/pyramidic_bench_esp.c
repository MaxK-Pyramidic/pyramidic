/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#include "pyramidic_bench.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "audio_element.h"
#include "esp_clk_tree.h"
#include "esp_log.h"
#include "ringbuf.h"

#if defined(CONFIG_IDF_TARGET_ARCH_XTENSA)
#include "xtensa/xt_perf_consts.h"
#include "xtensa_perfmon_access.h"
#endif

static const char *TAG = "PYRAMIDIC_BENCH";

typedef struct {
    bool enabled;
    uint32_t interval_ms;
    int64_t next_us;
} pyramidic_bench_heartbeat_t;

static pyramidic_bench_heartbeat_t s_heartbeat = {
    .enabled = false,
    .interval_ms = 1000,
    .next_us = 0,
};

static audio_element_handle_t bench_get(audio_pipeline_handle_t pipeline,
                                        const char *tag)
{
    return pipeline != NULL ? audio_pipeline_get_el_by_tag(pipeline, tag)
                            : NULL;
}

static size_t bench_rb_size(ringbuf_handle_t rb)
{
    return rb != NULL ? rb_get_size(rb) : 0;
}

int pyramidic_bench_discover_topology(audio_pipeline_handle_t pipeline,
                                  pyramidic_bench_topology_t *topology)
{
    if (pipeline == NULL || topology == NULL) {
        return PYRAMIDIC_BENCH_ERR_ARG;
    }

    memset(topology, 0, sizeof(*topology));

    audio_element_handle_t source = bench_get(pipeline, "source");
    audio_element_handle_t decoder = bench_get(pipeline, "decoder");
    /* The measured element carries the app's tag: "pyramidic" for our element,
       "audio_sonic" for the ADF reference element. Find whichever is wired. */
    audio_element_handle_t element = bench_get(pipeline, "pyramidic");
    if (element == NULL) {
        element = bench_get(pipeline, "audio_sonic");
    }
    audio_element_handle_t sink = bench_get(pipeline, "sink");

    topology->element_present = element != NULL;

    ringbuf_handle_t source_out =
        source != NULL ? audio_element_get_output_ringbuf(source) : NULL;
    ringbuf_handle_t decoder_in =
        decoder != NULL ? audio_element_get_input_ringbuf(decoder) : NULL;
    ringbuf_handle_t decoder_out =
        decoder != NULL ? audio_element_get_output_ringbuf(decoder) : NULL;
    ringbuf_handle_t element_in =
        element != NULL ? audio_element_get_input_ringbuf(element) : NULL;
    ringbuf_handle_t element_out =
        element != NULL ? audio_element_get_output_ringbuf(element) : NULL;
    ringbuf_handle_t sink_in =
        sink != NULL ? audio_element_get_input_ringbuf(sink) : NULL;

    topology->source_decoder_shared =
        source_out != NULL && source_out == decoder_in;
    topology->decoder_element_shared =
        decoder_out != NULL && decoder_out == element_in;
    topology->element_sink_shared =
        element_out != NULL && element_out == sink_in;

    topology->source_decoder_size = bench_rb_size(source_out);
    topology->decoder_element_size = bench_rb_size(decoder_out);
    topology->element_sink_size = bench_rb_size(element_out);

    return PYRAMIDIC_BENCH_OK;
}

bool pyramidic_bench_topology_is_wired(const pyramidic_bench_topology_t *topology)
{
    if (topology == NULL || !topology->element_present) {
        return false;
    }
    return topology->source_decoder_shared && topology->decoder_element_shared &&
           topology->element_sink_shared && topology->source_decoder_size > 0 &&
           topology->decoder_element_size > 0 && topology->element_sink_size > 0;
}

void pyramidic_bench_log_topology(const pyramidic_bench_topology_t *topology)
{
    if (topology == NULL) {
        return;
    }
    ESP_LOGI(TAG,
             "wiring: element=%d src->dec=%d/%u dec->el=%d/%u el->snk=%d/%u",
             topology->element_present, topology->source_decoder_shared,
             (unsigned)topology->source_decoder_size,
             topology->decoder_element_shared,
             (unsigned)topology->decoder_element_size,
             topology->element_sink_shared,
             (unsigned)topology->element_sink_size);
}

void pyramidic_bench_heartbeat_init(bool enabled, uint32_t interval_ms)
{
    s_heartbeat.enabled = enabled;
    s_heartbeat.interval_ms = interval_ms > 0 ? interval_ms : 1000;
    s_heartbeat.next_us = 0;
}

bool pyramidic_bench_heartbeat_tick(int64_t now_us, float rtf, uint32_t sink_bytes)
{
    if (!s_heartbeat.enabled) {
        return false;
    }
    if (s_heartbeat.next_us != 0 && now_us < s_heartbeat.next_us) {
        return false;
    }

    s_heartbeat.next_us = now_us + (int64_t)s_heartbeat.interval_ms * 1000;
    ESP_LOGI(TAG,
             "heartbeat: rtf=%.3f sink_bytes=%" PRIu32 " next_ms=%" PRIu32,
             rtf, sink_bytes, s_heartbeat.interval_ms);
    return true;
}

int pyramidic_bench_pmu_start(void)
{
#if defined(CONFIG_IDF_TARGET_ARCH_XTENSA)
    /* Rationale: the proven recipe: one counter, kernel count 0, trace
     * level -1, I_STALL_ALL. The CACHE_MISS sub-mask is not implemented on
     * LX6, so I_STALL_ALL is the portable diagnostic. */
    esp_err_t err = xtensa_perfmon_init(0, XTPERF_CNT_I_STALL,
                                        XTPERF_MASK_I_STALL_ALL, 0, -1);
    if (err != ESP_OK) {
        return PYRAMIDIC_BENCH_ERR_UNSUPPORTED;
    }
    xtensa_perfmon_reset(0);
    xtensa_perfmon_start();
    return PYRAMIDIC_BENCH_OK;
#else
    return PYRAMIDIC_BENCH_ERR_UNSUPPORTED;
#endif
}

uint32_t pyramidic_bench_pmu_stop(void)
{
#if defined(CONFIG_IDF_TARGET_ARCH_XTENSA)
    xtensa_perfmon_stop();
    return xtensa_perfmon_value(0);
#else
    return 0;
#endif
}

/* Rationale: the ratio must divide stall events by cycles actually run. A
 * hardcoded 240 MHz is wrong at any other CPU clock (for example 160 MHz on
 * ESP32-C3/ESP32-C6) and in any DVFS state; read the live CPU source once and
 * cache it. */
static uint32_t pyramidic_bench_cpu_hz(void)
{
    static uint32_t cached_hz = 0;
    if (cached_hz == 0) {
        uint32_t hz = 0;
        if (esp_clk_tree_src_get_freq_hz(
                SOC_MOD_CLK_CPU, ESP_CLK_TREE_SRC_FREQ_PRECISION_APPROX,
                &hz) == ESP_OK &&
            hz > 0) {
            cached_hz = hz;
        } else {
            cached_hz = 240000000u;
        }
    }
    return cached_hz;
}

float pyramidic_bench_pmu_stall_ratio(uint32_t stalls, uint64_t wall_us)
{
    if (wall_us == 0) {
        return -1.0f;
    }
    /* Rationale: cycles = wall_us * cpu_hz / 1e6; ratio = stalls / cycles. */
    return (float)stalls * 1e6f /
           ((float)wall_us * (float)pyramidic_bench_cpu_hz());
}

void pyramidic_bench_pmu_selftest(void)
{
#if defined(CONFIG_IDF_TARGET_ARCH_XTENSA)
    /* Rationale: prove the perfmon read path is alive before trusting a zero
     * from the run. Count CYCLES over a volatile spin (millions expected),
     * log the verdict, then re-arm the I-stall counter for the measurement. */
    volatile uint32_t acc = 0;
    if (xtensa_perfmon_init(0, XTPERF_CNT_CYCLES, 0xffff, 0, -1) != ESP_OK) {
        ESP_LOGW(TAG, "PMU DEAD (perfmon init failed)");
        (void)pyramidic_bench_pmu_start();
        return;
    }
    xtensa_perfmon_reset(0);
    xtensa_perfmon_start();
    for (uint32_t i = 0; i < 1000000; i++) {
        acc += i;
    }
    uint32_t cyc = xtensa_perfmon_value(0);
    xtensa_perfmon_stop();
    (void)acc;
    ESP_LOGI(TAG, "PMU %s cycles=%" PRIu32,
             cyc > 100000 ? "ALIVE" : "DEAD", cyc);
    (void)pyramidic_bench_pmu_start();
#endif
}

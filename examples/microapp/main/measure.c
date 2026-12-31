/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#include "measure.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rom/cache.h"
#include "sdkconfig.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"
#include "pyramidic_bench.h"
#include "pyramidic_element.h"

static const char *TAG = "MICROAPP_MEASURE";

#ifdef CONFIG_MICROAPP_HEARTBEAT
#define MICROAPP_HEARTBEAT_ENABLED true
#else
#define MICROAPP_HEARTBEAT_ENABLED false
#endif

#define SETTLE_US 1000000LL
#define WINDOW_US 5000000LL
/* Rationale: asset-fit guard: a sample is only meaningful when
 * the played output outlasts settle + window with 0.25 s of headroom; a
 * shorter asset drains mid-window and would score a dead tail. */
#define PROBE_FIT_MARGIN_US 250000LL
#define POLL_MS 10
/* Rationale: the heap probes walk the
 * allocator and cost the poll 12-38 ms/s when run every 10 ms tick. The
 * minima are diagnostics, not the measurement; sample them once per second
 * and keep the sink-position poll at 10 ms so window/anchor math is
 * unchanged. */
#define HEAP_SAMPLE_US 1000000LL
#define HEAP_SAMPLE_MS 1000
#define ANCHOR_TIMEOUT_US 60000000LL
#define FULL_TIMEOUT_US 60000000LL
#define WINDOW_HARD_CAP_US 30000000LL
#define PROGRESS_TICK_MS 2000

/* Rationale: heap-sample timestamp; reset at every run start so the first
 * sample is not skipped by a stale interval from the previous leg. */
static int64_t s_heap_last_us;

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static uint32_t sink_pos(microapp_pipeline_t *p)
{
    audio_element_info_t info = {0};
    if (p->sink != NULL &&
        audio_element_getinfo(p->sink, &info) == ESP_OK) {
        return (uint32_t)info.byte_pos;
    }
    return 0;
}

static bool state_finished(audio_element_handle_t el)
{
    if (el == NULL) {
        return true;
    }
    audio_element_state_t state = audio_element_get_state(el);
    return state == AEL_STATE_FINISHED || state == AEL_STATE_ERROR;
}

const char *microapp_build_sha8(void)
{
    static char text[17];
    if (text[0] == '\0') {
        const esp_app_desc_t *desc = esp_app_get_description();
        for (int i = 0; i < 8; i++) {
            snprintf(&text[i * 2], 3, "%02x", desc->app_elf_sha256[i]);
        }
    }
    return text;
}

/* Rationale: cache geometry for the MICROAPP_CONFIG machine line is derived
 * from ESP-IDF 5.1.6 target headers/macros, never target KB literals:
 * ESP32 from the PRO cache span (SOC_CACHE_PRO_LOW/HIGH in soc.h); S2 from
 * rom/cache.h MIN/MAX_CACHE_SIZE selected by its Kconfig cache choices;
 * S3 from its Kconfig byte sizes (the 16 KB data-cache choice configures a
 * 32 KB cache with half reserved for heap, so it reports half); C3 from
 * SOC_CACHE_MEMORY_IBANK_SIZE; C6 from rom/cache.h CACHE_MEMORY_IBANK_SIZE.
 * Where I/D share one cache (ESP32, C3, C6), the bank is counted on the I
 * side and dcache_kb is 0 (0 means no separate cache; -1 is only possible on
 * an unrecognized target). */
static int board_icache_kb(void)
{
#if defined(CONFIG_IDF_TARGET_ESP32)
    return (SOC_CACHE_PRO_HIGH - SOC_CACHE_PRO_LOW) / 1024;
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
#if defined(CONFIG_ESP32S2_INSTRUCTION_CACHE_16KB)
    return MAX_CACHE_SIZE / 1024;
#else
    return MIN_CACHE_SIZE / 1024;
#endif
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
    return CONFIG_ESP32S3_INSTRUCTION_CACHE_SIZE / 1024;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
    return SOC_CACHE_MEMORY_IBANK_SIZE / 1024;
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
    return CACHE_MEMORY_IBANK_SIZE / 1024;
#else
    return -1;
#endif
}

static int board_dcache_kb(void)
{
#if defined(CONFIG_IDF_TARGET_ESP32)
    return 0;
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
#if defined(CONFIG_ESP32S2_DATA_CACHE_16KB)
    return MAX_CACHE_SIZE / 1024;
#elif defined(CONFIG_ESP32S2_DATA_CACHE_8KB)
    return MIN_CACHE_SIZE / 1024;
#else
    return 0;
#endif
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#if defined(CONFIG_ESP32S3_DATA_CACHE_16KB)
    return (CONFIG_ESP32S3_DATA_CACHE_SIZE / 2) / 1024;
#else
    return CONFIG_ESP32S3_DATA_CACHE_SIZE / 1024;
#endif
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
    return 0;
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
    return 0;
#else
    return -1;
#endif
}

static int board_flash_mb(void)
{
#if defined(CONFIG_ESPTOOLPY_FLASHSIZE_1MB)
    return 1;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_2MB)
    return 2;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_4MB)
    return 4;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_8MB)
    return 8;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_16MB)
    return 16;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_32MB)
    return 32;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_64MB)
    return 64;
#elif defined(CONFIG_ESPTOOLPY_FLASHSIZE_128MB)
    return 128;
#else
    return 0;
#endif
}

/* Rationale: PSRAM size purely from Kconfig (no PSRAM API include needed).
 * Name families cover old MB-style and new Mbit-style symbols; none defined
 * means no PSRAM (true for the whole v1 fleet). Unknown future names also
 * yield 0 — documented, not silent: the README says 0 covers absent. */
static unsigned board_psram_kb(void)
{
#if defined(CONFIG_SPIRAM_SIZE_16MB) || defined(CONFIG_SPIRAM_SIZE_128MBITS)
    return 16u * 1024u;
#elif defined(CONFIG_SPIRAM_SIZE_8MB) || defined(CONFIG_SPIRAM_SIZE_64MBITS)
    return 8u * 1024u;
#elif defined(CONFIG_SPIRAM_SIZE_4MB) || defined(CONFIG_SPIRAM_SIZE_32MBITS)
    return 4u * 1024u;
#elif defined(CONFIG_SPIRAM_SIZE_2MB) || defined(CONFIG_SPIRAM_SIZE_16MBITS)
    return 2u * 1024u;
#else
    return 0;
#endif
}

/* Rationale: one machine-readable memory-geometry line per leg, printed at
 * the leg's end just before its RESULT, from values snapshotted at run start
 * (pipeline rings and the live core are both in hand only then). Agents
 * parsing claims need the exact allocation ask, not an inference from the
 * human fingerprint. The feed object reports the mode; the flash object
 * reports the driver's runtime read mode plus the Kconfig frequency.
 * RESULT/AB lines stay schema 1. */
static void print_config(const char *mode, const microapp_flavour_t *flavour,
                         microapp_element_t element,
                         const microapp_run_t *run)
{
    microapp_ring_sizes_t rings =
        microapp_pipeline_ring_sizes(flavour->codec);
    printf("MICROAPP_CONFIG {\"schema\":3,\"mode\":\"%s\",\"flavour\":\"%s\","
           "\"element\":\"%s\","
           "\"cpu_mhz\":%d,\"icache_kb\":%d,\"dcache_kb\":%d,"
           "\"psram_kb\":%u,\"flash_mb\":%d,"
           "\"flash\":{\"mode\":\"%s\",\"freq_mhz\":%d,"
           "\"mode_source\":\"esp_flash\",\"freq_source\":\"kconfig\"},"
           "\"rings\":{\"src\":%d,\"dec\":%d,\"element\":%d},"
           "\"feed\":{\"wait_ms\":%d,\"mode\":%d,\"calls\":%d,"
           "\"bytes\":%d,\"dry\":%d,\"max_burst\":%d},"
           "\"output\":{\"page_frames\":%d,\"page_bytes\":%d,"
           "\"start_pages\":%d,\"max_pages\":%d,\"pages_high\":%d,"
           "\"pages_alloc\":%d},"
           "\"core\":{\"w_frames\":%d,\"in\":%d,\"in_page_bytes\":%d,"
           "\"in_page_frames\":%d,\"in_pages_cfg\":%d,\"in_pages_cap\":%d,"
           "\"in_pages_alloc\":%d,\"in_pages_high\":%d,"
           "\"out\":%d,\"skip3\":%d,"
           "\"skipn\":%d,\"budget_frames\":%d,\"gs\":%d},"
           "\"heap_kb\":%u,\"largest_kb\":%u}\n",
           mode, flavour->name, microapp_element_name(element),
           CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
           board_icache_kb(), board_dcache_kb(),
           board_psram_kb(), board_flash_mb(),
           microapp_flash_mode_id(), microapp_flash_freq_mhz(),
           rings.source, rings.decoder, rings.element,
           run->run_core.feed_wait_ms, run->run_core.feed_mode,
           run->run_core.feed_calls, run->run_core.feed_bytes,
           run->run_core.feed_dry, run->run_core.feed_max_burst,
           run->run_core.output_page_frames, run->run_core.output_page_bytes,
           run->run_core.output_start_pages, run->run_core.output_max_pages,
           run->run_core.output_pages_high, run->run_core.output_pages_alloc,
           run->run_core.max_required_frames, run->run_core.input_bytes,
           run->run_core.input_page_bytes, run->run_core.input_page_frames,
           run->run_core.input_pages_cfg, run->run_core.input_pages_cap,
           run->run_core.input_pages_alloc, run->run_core.input_pages_high,
           run->run_core.output_bytes,
           run->run_core.skip3_bytes, run->run_core.skipn_bytes,
           run->run_core.budget_frames,
           run->run_core.grid_snap,
           (unsigned)run->run_heap_kb,
           (unsigned)run->run_largest_kb);
}

/* Rationale: the money lines must survive a fast scroll — the decision
 * isolated inside a rule-off box, raw printf like the beat (no green
 * prefix). RESULT and DESCENT share the shape so the eye finds either in
 * the same place; the label says which decision it is. Per-probe verdicts
 * stay single-line so the climb narrative keeps its shape. The PYRAMIDIC_BENCH
 * JSON + MICROAPP_RESULT lines stay adjacent as the machine appendix; the
 * banner is what the human reads. */
static void print_banner(const char *label, const char *mode,
                         const microapp_flavour_t *flavour,
                         microapp_element_t element,
                         const char *headline, const char *detail,
                         const char *trail)
{
    printf("==============================================================\n");
    printf("%s [%s] %s %s %s\n", label, mode,
           microapp_element_tag(element),
           microapp_codec_tag(flavour->codec), flavour->name);
    printf("  %s\n", headline);
    if (detail != NULL && detail[0] != '\0') {
        printf("  %s\n", detail);
    }
    if (trail != NULL && trail[0] != '\0') {
        printf("  %s\n", trail);
    }
    printf("==============================================================\n");
}

/* Rationale: the asset-fit rule and the move banners share one estimate:
 * output seconds at the asked speed. Negative means unknown -> full play. */
static float probe_output_seconds(const microapp_probe_ctx_t *ctx, float target)
{
    if (ctx->flavour->input_seconds <= 0.0f || target <= 0.0f ||
        ctx->flavour->nominal_rate <= 0 || ctx->flavour->dsp_rate <= 0) {
        return -1.0f;
    }
    return ctx->flavour->input_seconds * (float)ctx->flavour->nominal_rate /
           target / (float)ctx->flavour->dsp_rate;
}

/* Rationale: the move banners state why the mode was chosen, so the log
 * explains itself: full when the output is shorter than the sample floor,
 * otherwise the settle+window method and the output that outlasts it. */
static void format_probe_reason(const microapp_probe_ctx_t *ctx, float target,
                                bool full, char *buf, size_t len)
{
    float settle_s = (float)SETTLE_US / 1000000.0f;
    float window_s = (float)WINDOW_US / 1000000.0f;
    float floor_s =
        (float)(SETTLE_US + WINDOW_US + PROBE_FIT_MARGIN_US) / 1000000.0f;
    float out_s = probe_output_seconds(ctx, target);
    if (out_s < 0.0f) {
        snprintf(buf, len, "full playback: asset length unknown");
        return;
    }
    if (full) {
        snprintf(buf, len,
                 "full playback: %.1f s output < %.2f s sample floor", out_s,
                 floor_s);
    } else {
        snprintf(buf, len,
                 "%.0f s settle + %.0f s window: %.1f s output >= %.2f s floor",
                 settle_s, window_s, out_s, floor_s);
    }
}

/* Rationale: the verdict prints before the bench computes the next target,
 * so a move announces itself at the next probe's start, where the target is
 * known — in the same banner lane as RESULT, not the green status chatter
 * the eye skips. CLIMB and DESCENT are the same shape with the direction
 * swapped, so the search reads as one story. */
static const char *banner_mode(const char *mode);

static void print_move_banner(const char *label, const char *direction,
                              const microapp_probe_ctx_t *ctx, float target,
                              bool full)
{
    char headline[96];
    char detail[128];
    char reason[96];
    snprintf(headline, sizeof(headline), "speeding %s from %.3fx to %.3fx",
             direction, ctx->last_target, target);
    format_probe_reason(ctx, target, full, reason, sizeof(reason));
    snprintf(detail, sizeof(detail), "%s %.3fx (%s)", direction,
             fabsf(target - ctx->last_target), reason);
    print_banner(label, banner_mode(ctx->mode), ctx->flavour, ctx->element,
                 headline, detail, NULL);
}

static void print_climb_banner(const microapp_probe_ctx_t *ctx, float target,
                               bool full)
{
    print_move_banner("CLIMB", "up", ctx, target, full);
}

static void print_descent_banner(const microapp_probe_ctx_t *ctx, float target,
                                 bool full)
{
    print_move_banner("DESCENT", "down", ctx, target, full);
}

int microapp_run_once(microapp_probe_ctx_t *ctx, float target, bool full,
                      microapp_run_t *out)
{
    memset(out, 0, sizeof(*out));
    out->target = target;
    out->rc = -1;
    s_heap_last_us = 0;

    microapp_pipeline_t pipeline;
    esp_err_t err = microapp_pipeline_build(&pipeline, ctx->flavour,
                                            ctx->element, target);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pipeline build failed: %d", (int)err);
        return -1;
    }

    /* Rationale: the poll loop must own the timeline from t=0. Raising our
     * priority only AFTER pipeline_start starved the first poll — the whole
     * asset played (and the source exhausted) before the anchor fired,
     * scoring played=0B. Raise priority before starting the pipeline; the
     * S2 keeps one extra level of headroom for USB-CDC. */
    UBaseType_t old_prio = uxTaskPriorityGet(NULL);
#if defined(CONFIG_IDF_TARGET_ESP32S2)
    vTaskPrioritySet(NULL, configMAX_PRIORITIES - 3);
#else
    vTaskPrioritySet(NULL, configMAX_PRIORITIES - 1);
#endif

    err = microapp_pipeline_start(&pipeline);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pipeline start failed: %d", (int)err);
        vTaskPrioritySet(NULL, old_prio);
        microapp_pipeline_stop_destroy(&pipeline);
        return -1;
    }

    /* Rationale: an early 0.949x artifact came from here — bytes was a frozen
     * anchor sample divided by a timeout wall. Both RTFs are honest deltas
     * now: window_rtf over the 1–6 s slice, full_rtf over anchor-to-drain. */
    int64_t anchor_us = 0;
    int64_t window_start_us = 0;
    int64_t window_end_us = 0;
    int64_t last_tick_ms = 0;
    uint32_t sink_start = 0;
    uint32_t sink_max = 0;
    uint32_t win_start_pos = 0;
    uint32_t win_end_pos = 0;
    bool win_start_seen = false;
    bool win_end_seen = false;
    float window_rtf = 0.0f;
    int64_t start_us = now_us();
    bool failed = false;

    audio_element_handle_t sentinel =
        pipeline.element != NULL ? pipeline.element : pipeline.decoder;

    /* Bytes per output second follow the configured channel count — the
     * flavour table's expectation, verified against music-info at run time. */
    int out_bps = ctx->flavour->dsp_rate * pipeline.channels * 2;

    ESP_LOGI(TAG, "run start: %s @ %.3fx (%s, cpu=%dMHz)",
             microapp_element_name(ctx->element), target,
             full ? "full playback" : "5s window probe",
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);

    /* Rationale: snapshot the at-open geometry for the CONFIG line. Heap is
     * taken here (peak-pressure moment); the core sizes follow lazily below
     * (the stream opens async in the element task, so a run-start read
     * races and yields zeros). ADF legs keep the zeroed core. */
    out->run_heap_kb = (uint32_t)(esp_get_free_heap_size() / 1024u);
    out->run_largest_kb =
        (uint32_t)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024u);
    /* Rationale: minima start at the open-time values and are sampled at
     * HEAP_SAMPLE_US below, so the banner reports the run's lowest free heap /
     * largest block, not just the snapshot. Sampling can miss a transient;
     * the sample period is printed with the value. */
    out->run_min_heap_kb = out->run_heap_kb;
    out->run_min_largest_kb = out->run_largest_kb;

    for (;;) {
        int64_t t = now_us();
        if (t - s_heap_last_us >= HEAP_SAMPLE_US) {
            s_heap_last_us = t;
            uint32_t free_kb =
                (uint32_t)(esp_get_free_heap_size() / 1024u);
            uint32_t largest_kb =
                (uint32_t)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) /
                           1024u);
            if (free_kb < out->run_min_heap_kb) {
                out->run_min_heap_kb = free_kb;
            }
            if (largest_kb < out->run_min_largest_kb) {
                out->run_min_largest_kb = largest_kb;
            }
        }
        /* Rationale: lazy core snapshot. The element task opens the stream
         * after pipeline start returns, and a blocking log line inside open
         * can yield between create (W set) and configure (budget set) — a
         * run-start read latched zeros on S2. Gate on budget too: configure
         * always sets it, so both set means fully built. One cheap flag
         * check per tick after. */
        if (!out->has_config &&
            ctx->element == MICROAPP_ELEMENT_PYRAMIDIC &&
            pipeline.element != NULL) {
            pyramidic_stream_sizes_t sizes = {0};
            if (pyramidic_element_stream_sizes(pipeline.element, &sizes) ==
                    ESP_OK &&
                sizes.max_required_frames > 0 && sizes.budget_frames > 0) {
                out->run_core = sizes;
                out->has_config = true;
            }
        }
        microapp_pipeline_pump(&pipeline);
        t = now_us();
        uint32_t pos = sink_pos(&pipeline);
        if (pos > sink_max) {
            sink_max = pos;
        }

        if (anchor_us == 0) {
            if (sink_max > 0) {
                anchor_us = t;
                sink_start = sink_max;
                window_start_us = anchor_us + SETTLE_US;
                window_end_us = window_start_us + WINDOW_US;
                last_tick_ms = t / 1000;
                 ESP_LOGI(TAG,
                          "playback started: benchmarking from pos=%" PRIu32,
                          sink_max);
            } else if (t - start_us > ANCHOR_TIMEOUT_US) {
                ESP_LOGE(TAG, "no audio arrived (anchor timeout)");
                failed = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
            continue;
        }

        if (!win_start_seen && t >= window_start_us) {
            win_start_seen = true;
            win_start_pos = sink_max;
        }
        if (!win_end_seen && t >= window_end_us) {
            win_end_seen = true;
            win_end_pos = sink_max;
            if (out_bps > 0) {
                float out_s = (float)(win_end_pos - win_start_pos) /
                              (float)out_bps;
                window_rtf = out_s * target / ((float)WINDOW_US / 1000000.0f);
            }
            out->window_bytes = win_end_pos - win_start_pos;
            out->window_us = WINDOW_US;
             ESP_LOGI(TAG,
                       "WINDOW: %s asked %.3f got %.3f (%uB in 5.0s)",
                       microapp_element_tag(ctx->element), target, window_rtf,
                       (unsigned)out->window_bytes);
            if (!full) {
                /* Rationale: seamless promotion: in the fine
                 * search a sample that holds IS the candidate, so keep the
                 * same pipeline running to the asset end instead of paying a
                 * second full run. A sample that misses descends. */
                float threshold =
                    target * (1.0f - ctx->tolerance_pct / 100.0f);
                if (ctx->binary_phase && window_rtf >= threshold) {
                    full = true;
                    ESP_LOGI(TAG,
                             "window held — continuing to full validation");
                } else {
                    break;
                }
            } else {
                ESP_LOGI(TAG,
                         "window held — playing to the end of the asset");
            }
        }

        if (t / 1000 - last_tick_ms >= PROGRESS_TICK_MS) {
            last_tick_ms = t / 1000;
            float elapsed_s = (float)(t - anchor_us) / 1000000.0f;
            float cur_rtf = 0.0f;
            if (elapsed_s > 0.0f && out_bps > 0) {
                float out_s = (float)(sink_max - sink_start) /
                              (float)out_bps;
                cur_rtf = out_s * target / elapsed_s;
            }
            out->window_rtf = cur_rtf;
            microapp_pipeline_log_progress(&pipeline, target, cur_rtf,
                                           sink_max, sink_start);
            if (ctx->heartbeat) {
                pyramidic_bench_heartbeat_tick(t, cur_rtf, sink_max);
            }
        }

        if (pipeline.element_error) {
            failed = true;
            break;
        }

        /* Full runs end when the DSP drains the asset; window probes already
         * left at the window edge. Timeouts are backstops, not the ruler. */
        if (full && state_finished(sentinel)) {
            break;
        }
        if (full && t - anchor_us >= FULL_TIMEOUT_US) {
            ESP_LOGW(TAG, "full-run cap reached (60s), scoring what played");
            break;
        }
        if (!full && t - anchor_us >= WINDOW_HARD_CAP_US) {
            ESP_LOGE(TAG, "window probe stalled");
            failed = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }

    if (!failed) {
        out->music_info_seen = pipeline.music_info_seen;
        out->decoded_rate = pipeline.music_info_seen
                                ? pipeline.decoded_rate
                                : ctx->flavour->dsp_rate;
        out->decoded_channels = pipeline.music_info_seen
                                    ? pipeline.decoded_channels
                                    : pipeline.channels;
        out->decoded_bits = pipeline.music_info_seen ? pipeline.decoded_bits : 16;

        if (anchor_us == 0) {
            anchor_us = start_us;
            sink_start = 0;
        }
        int64_t end_us = now_us();
        int64_t wall = end_us - anchor_us;
        if (wall <= 0) {
            wall = 1;
        }
        /* Honest deltas: total played since the anchor, window slice above. */
        uint32_t total_bytes =
            sink_max >= sink_start ? sink_max - sink_start : 0;
        if (!win_end_seen && win_start_seen && out_bps > 0) {
            /* Asset drained mid-window: score the partial slice. */
            win_end_pos = sink_max;
            int64_t slice_us = end_us - window_start_us;
            if (slice_us > 0) {
                float out_s = (float)(win_end_pos - win_start_pos) /
                              (float)out_bps;
                window_rtf = out_s * target / ((float)slice_us / 1000000.0f);
                out->window_bytes = win_end_pos - win_start_pos;
                out->window_us = slice_us;
            }
        }
        float full_rtf = 0.0f;
        if (out_bps > 0) {
            float out_s = (float)total_bytes / (float)out_bps;
            full_rtf = out_s * target / ((float)wall / 1000000.0f);
        }
        out->window_rtf = win_start_seen ? window_rtf : full_rtf;
        out->full_rtf = full ? full_rtf : 0.0f;
        out->sink_bytes = total_bytes;
        out->wall_us = wall;
        out->was_full = full;
        /* Input-side frames on the input basis: output_seconds × target.
         * Rationale: the decoder element's counter is not a cumulative PCM
         * total, and the sink delta is post-speedup — but input_seconds =
         * output_seconds × target is exact for a constant-target run, and it
         * is stable across runs (same asset ⇒ same input length), which makes
         * it a reliable run field. */
        out->decoder_frames = 0;
        if (out_bps > 0 && ctx->flavour->dsp_rate > 0) {
            float in_seconds =
                ((float)total_bytes / (float)out_bps) * target;
            out->decoder_frames =
                (uint64_t)(in_seconds * (float)ctx->flavour->dsp_rate);
        }
        if (full) {
            ESP_LOGI(TAG,
                     "RUN DONE: %s asked %.3f window %.3f full %.3f (%.1f%%) "
                     "played %.1f/%.1fs",
                     microapp_element_tag(ctx->element), target,
                     out->window_rtf, out->full_rtf,
                     out->full_rtf > 0.0f ? 100.0f * out->full_rtf / target
                                          : 0.0f,
                     out_bps > 0 ? (float)total_bytes / (float)out_bps : 0.0f,
                     ctx->flavour->input_seconds > 0.0f
                         ? ctx->flavour->input_seconds *
                           (float)ctx->flavour->nominal_rate / target /
                           (float)ctx->flavour->dsp_rate
                         : 0.0f);
        } else {
            ESP_LOGI(TAG,
                     "RUN DONE: %s asked %.3f window %.3f (probe, %.1f%%) "
                     "played %.1f/%.1fs",
                     microapp_element_tag(ctx->element), target,
                     out->window_rtf,
                     out->window_rtf > 0.0f ? 100.0f * out->window_rtf / target
                                            : 0.0f,
                     out_bps > 0 ? (float)total_bytes / (float)out_bps : 0.0f,
                     ctx->flavour->input_seconds > 0.0f
                         ? ctx->flavour->input_seconds *
                           (float)ctx->flavour->nominal_rate / target /
                           (float)ctx->flavour->dsp_rate
                         : 0.0f);
        }
        out->rc = 0;
    } else {
        out->rc = -2;
    }

    /* Rationale: refresh the geometry snapshot while the stream is still
     * open, so page high-water and allocation counts describe the full run
     * rather than the open-time state (page counters only reach their
     * high-water once the run has pushed pages; an early read shows zeros).
     * The element task owns the stream; these are diagnostic int reads and
     * the values are stale-safe by construction. */
    if (ctx->element == MICROAPP_ELEMENT_PYRAMIDIC && pipeline.element != NULL) {
        pyramidic_stream_sizes_t sizes = {0};
        if (pyramidic_element_stream_sizes(pipeline.element, &sizes) == ESP_OK &&
            sizes.max_required_frames > 0) {
            out->run_core = sizes;
            out->has_config = true;
        }
    }

    microapp_pipeline_stop_destroy(&pipeline);
    vTaskPrioritySet(NULL, old_prio);
    return out->rc;
}

/* Rationale: a downward move after a failed window is the candidate ceiling.
 * It drives the descent announcement; probe mode itself follows the
 * asset-fit rule, so this no longer selects full runs. */
static bool is_descent(const microapp_probe_ctx_t *ctx, float target)
{
    return ctx->last_target > 0.0f &&
           target < ctx->last_target - 0.001f && ctx->last_failed;
}

static bool is_climb(const microapp_probe_ctx_t *ctx, float target)
{
    return ctx->last_target > 0.0f &&
           target > ctx->last_target + 0.001f;
}

/* Rationale: asset-fit rule: the sample costs 6 s of wall; if the
 * asset would drain inside settle + window + guard, play it fully from the
 * start (correctness over speed). Unknown length -> full. */
static bool sample_fits_asset(const microapp_probe_ctx_t *ctx, float target)
{
    float out_s = probe_output_seconds(ctx, target);
    if (out_s < 0.0f) {
        return false;
    }
    return out_s >= (float)(SETTLE_US + WINDOW_US + PROBE_FIT_MARGIN_US) /
                        1000000.0f;
}

static bool should_full_run(microapp_probe_ctx_t *ctx, float target)
{
    /* Rationale: probe mode follows the asset, not the climb/descent
     * direction: sample only when the output outlasts it. Downward moves
     * still use the 6 s sample; a sample that holds continues in the same
     * run to the full evaluation. */
    return !sample_fits_asset(ctx, target);
}

static int probe_cb(void *vctx, float target, float *achieved, bool *was_full)
{
    microapp_probe_ctx_t *ctx = (microapp_probe_ctx_t *)vctx;
    bool full = should_full_run(ctx, target);
    const char *phase = ctx->binary_phase ? "narrowing" : "rising";
    ctx->probe_index++;
    if (is_descent(ctx, target)) {
        print_descent_banner(ctx, target, full);
    } else if (is_climb(ctx, target)) {
        print_climb_banner(ctx, target, full);
    } else {
        ESP_LOGI(TAG, "search probe %d: asking %.3fx of %s (%s, %s)",
                 ctx->probe_index, target, microapp_element_name(ctx->element),
                 phase, full ? "full playback" : "5s window");
    }
    /* Rationale: this run snapshot lives in .bss, not on the main stack.
     * microapp_run_t embeds the enlarged pyramidic_stream_sizes_t, and the
     * A/B contexts plus probe-run copies overflow the 3584 B main stack.
     * The app runs one measurement at a time, so static is safe. */
    static microapp_run_t run;
    if (microapp_run_once(ctx, target, full, &run) != 0) {
        /* Rationale: fail carries config — a dead leg's geometry (and heap)
         * is forensically hotter than a live one's. Snapshot was taken at
         * run start when the pipeline started; pre-start deaths print
         * nothing. */
        if (run.has_config) {
            print_config(ctx->mode, ctx->flavour, ctx->element, &run);
        }
        ESP_LOGW(TAG, "search probe %d: pipeline failed at %.3fx",
                 ctx->probe_index, target);
        return PYRAMIDIC_BENCH_ERR_STREAM;
    }

    *achieved = run.was_full ? run.full_rtf : run.window_rtf;
    *was_full = run.was_full;
    float threshold = target * (1.0f - ctx->tolerance_pct / 100.0f);
    bool success = *achieved >= threshold;
    ctx->last_target = target;
    ctx->last_failed = !success;
    if (!success) {
        ctx->binary_phase = true;
    }
    if (run.was_full) {
        ctx->last_full_target = target;
        ctx->last_full_rtf = run.full_rtf;
        ctx->last_full_run = run;
    }
    /* Rationale: this verdict line is the search narrative — asked vs
     * achieved vs tolerance, and what the search does next. */
    ESP_LOGI(TAG,
             "PROBE %d %s: %s asked %.3fx got %.3f (need >= %.3f) — %s",
             ctx->probe_index, success ? "HELD" : "BELOW",
             microapp_element_tag(ctx->element), target, *achieved,
             threshold,
             run.was_full ? (success ? "ceiling validated, search ends"
                                     : "full playback drifted, narrowing "
                                       "further")
                          : (success ? "leapt, asking higher next"
                                     : "widening missed, narrowing next "
                                       "(downward moves sample)"));
    return PYRAMIDIC_BENCH_OK;
}

/* Rationale: the reference element's documented range, named once. esp-adf
 * v2.7 audio_sonic accepts pitch [0.2, 4.0] and speed [0.1, 8.0] and rejects
 * values outside them with ESP_ERR_INVALID_ARG. This app is v1 time-stretch
 * only (pitch 1.0), so only the speed pair matters here. */
#define MICROAPP_ADF_REF_MIN_SPEED 0.1f
#define MICROAPP_ADF_REF_MAX_SPEED 8.0f

static float run_ceiling(microapp_probe_ctx_t *ctx, float start,
                         float tolerance, float max_speed,
                         microapp_run_t *full_out, bool *ok)
{
    *ok = false;
    /* Rationale: the Kconfig maximum is the app's search policy, not a
     * device limit. Each element owns its hard range: Pyramidic asks the
     * element getters (floor 0.1x, ceiling = core cap 64x); the ADF reference element uses
     * its named ADF-documented pair (0.1-8.0x). The effective max is the
     * policy clamped to that owned cap, so the search never asks an element
     * for an out-of-range probe. The search start stays the app's lower policy
     * bound; the element floor is logged as context, not applied. */
    float element_min;
    float core_cap;
    float element_max = max_speed;
    if (ctx->element == MICROAPP_ELEMENT_ADF_REF) {
        element_min = MICROAPP_ADF_REF_MIN_SPEED;
        core_cap = MICROAPP_ADF_REF_MAX_SPEED;
    } else {
        element_min = pyramidic_element_get_min_speed();
        core_cap = pyramidic_element_get_max_speed();
    }
    if (element_max > core_cap) {
        element_max = core_cap;
    }
    if (start > element_max) {
        start = element_max;
    }
    ESP_LOGI(TAG,
             "search policy: %s policy_max=%.1fx effective_max=%.1fx "
             "core_cap=%.1fx element_min=%.1fx start=%.1fx",
             microapp_element_name(ctx->element), max_speed, element_max,
             core_cap, element_min, start);
    /* Rationale: the first search probe starts cold, so it stays a plain
     * start line; climbs announce themselves only once a target rises. */
    ctx->last_target = 0.0f;
    ctx->last_failed = false;
    ctx->last_full_target = 0.0f;
    ctx->last_full_rtf = 0.0f;
    memset(&ctx->last_full_run, 0, sizeof(ctx->last_full_run));
    ctx->probe_index = 0;
    ctx->binary_phase = false;

    ESP_LOGI(TAG, "ceiling search: %s from %.2fx to %.2fx, tolerance %.1f%% (rise, then narrow)",
             microapp_element_name(ctx->element), start, element_max, tolerance);
    int status = PYRAMIDIC_BENCH_ERR_ARG;
    float ceiling = pyramidic_bench_find_ceiling(probe_cb, ctx, start, tolerance,
                                             element_max, &status);
    if (status != PYRAMIDIC_BENCH_OK || ceiling <= 0.0f) {
        ESP_LOGE(TAG, "ceiling search failed: status=%d", status);
        return -1.0f;
    }
    if (fabsf(ctx->last_full_target - ceiling) > 0.01f) {
        ESP_LOGI(TAG, "ceiling %.3fx was never played fully — validating now",
                 ceiling);
        /* Rationale: .bss, not the main stack (same A/B margin fix). */
        static microapp_run_t run;
        if (microapp_run_once(ctx, ceiling, true, &run) != 0) {
            if (run.has_config) {
                print_config(ctx->mode, ctx->flavour, ctx->element, &run);
            }
            return -1.0f;
        }
        ctx->last_full_target = ceiling;
        ctx->last_full_rtf = run.full_rtf;
        ctx->last_full_run = run;
    }
    /* Rationale: the bench probes max_speed itself before returning it. Only
     * claim the true ceiling is above the cap when the full validation run
     * also meets tolerance; otherwise report the cap window-vs-full miss. */
    if (ceiling >= element_max - 0.01f) {
        float cap_threshold = ceiling * (1.0f - tolerance / 100.0f);
        if (ctx->last_full_rtf >= cap_threshold) {
            if (ctx->element == MICROAPP_ELEMENT_ADF_REF) {
                ESP_LOGW(TAG,
                         "ceiling hit the %.1fx cap; true ceiling is above "
                         "(esp-adf documented audio_sonic cap)",
                         element_max);
            } else {
                ESP_LOGW(TAG,
                         "ceiling hit the %.1fx cap; true ceiling is above "
                         "(core clamp)",
                         element_max);
            }
        } else {
            ESP_LOGW(TAG,
                     "ceiling hit the %.1fx cap, but full playback (%.3f) "
                     "fell below tolerance (%.3f)",
                     element_max, ctx->last_full_rtf, cap_threshold);
        }
    }
    *full_out = ctx->last_full_run;
    *ok = true;
    return ceiling;
}

static const char *banner_mode(const char *mode)
{
    return strcmp(mode, "ab") == 0 ? "A-B" : mode;
}

static void print_bench(microapp_element_t element,
                        const microapp_run_t *run)
{
    char bench_line[256];
    pyramidic_bench_result_t bench = {0};
    int bench_ch = run->decoded_channels > 0 ? run->decoded_channels : 2;
    bench.input_frames = run->decoder_frames;
    bench.output_frames = run->sink_bytes / (uint32_t)(bench_ch * 2);
    bench.wall_us = run->wall_us;
    bench.rtf = run->full_rtf;
    if (pyramidic_bench_format_report(&bench, microapp_element_name(element),
                                  bench_line, sizeof(bench_line)) ==
        PYRAMIDIC_BENCH_OK) {
        printf("%s\n", bench_line);
    }
}

static void print_result(const char *mode, const microapp_flavour_t *flavour,
                         microapp_element_t element, float ceiling,
                         const microapp_run_t *run, bool machine)
{
    char headline[128];
    char detail[96];
    char flash_line[64];
    snprintf(headline, sizeof(headline),
             "ACHIEVED %.3fx at asked %.3fx (%.1f%%)",
             run->full_rtf, run->target,
             run->full_rtf > 0.0f ? 100.0f * run->full_rtf / run->target
                                  : 0.0f);
    snprintf(detail, sizeof(detail),
             "min heap %uK / largest %uK (sampled %u ms)",
             (unsigned)run->run_min_heap_kb,
             (unsigned)run->run_min_largest_kb, (unsigned)HEAP_SAMPLE_MS);
    snprintf(flash_line, sizeof(flash_line),
             "flash %s / %dMHz (mode: driver, freq: build)",
             microapp_flash_mode_name(), microapp_flash_freq_mhz());
    print_banner("RESULT", banner_mode(mode), flavour, element, headline,
                 detail, machine ? flash_line : NULL);

    /* Single mode: the leg end IS the run end, so the machine appendix
     * (CONFIG + bench) stays inline here. A/B legs pass machine=false and
     * the appendix for both legs prints once at the very end instead. */
    if (machine) {
        print_config(mode, flavour, element, run);
        print_bench(element, run);
    }

    printf("MICROAPP_RESULT {\"schema\":1,\"mode\":\"%s\",\"flavour\":\"%s\","
           "\"codec\":\"%s\",\"nominal_rate\":%d,\"decoded_rate\":%d,"
           "\"dsp_rate\":%d,\"path\":\"%s\",\"element\":\"%s\","
           "\"target\":%.3f,\"ceiling\":%.3f,"
           "\"window_rtf\":%.3f,\"full_rtf\":%.3f,"
           "\"min_heap_kb\":%u,\"min_largest_kb\":%u,"
           "\"frames\":%" PRIu64 ",\"wall_us\":%" PRId64 ","
           "\"music_info\":%s,\"build\":\"%s\"}\n",
           mode, flavour->name, microapp_codec_name(flavour->codec),
           flavour->nominal_rate, run->decoded_rate, flavour->dsp_rate,
           microapp_path_id(flavour->dsp_rate),
           microapp_element_name(element), run->target, ceiling,
           run->window_rtf, run->full_rtf,
           (unsigned)run->run_min_heap_kb,
           (unsigned)run->run_min_largest_kb,
           run->decoder_frames, run->wall_us,
           run->music_info_seen ? "true" : "false", microapp_build_sha8());
}

static void print_error(const char *mode, const microapp_flavour_t *flavour,
                        microapp_element_t element, int rc)
{
    printf("MICROAPP_ERROR {\"schema\":1,\"mode\":\"%s\",\"element\":\"%s\","
           "\"flavour\":\"%s\",\"rc\":%d}\n",
           mode, microapp_element_name(element), flavour->name, rc);
}

static void countdown_next(const char *next)
{
    ESP_LOGI(TAG, "3 s countdown: %s next", next);
    vTaskDelay(pdMS_TO_TICKS(3000));
}

void microapp_measure_single(const microapp_flavour_t *flavour,
                             microapp_element_t element)
{
    const float start = (float)CONFIG_MICROAPP_START_SPEED / 10.0f;
    const float tolerance = (float)CONFIG_MICROAPP_TOLERANCE_PCT / 10.0f;
    const float max_speed = (float)CONFIG_MICROAPP_MAX_SPEED / 10.0f;

    ESP_LOGI(TAG, "single mode: %s, start=%.1fx tol=%.1f%%",
             microapp_element_name(element), start, tolerance);

    /* Rationale: keep single-mode state in .bss (same 3584 B main-stack
     * margin fix as microapp_measure_ab). */
    static microapp_probe_ctx_t ctx;
    static microapp_run_t run;
    memset(&ctx, 0, sizeof(ctx));
    ctx.flavour = flavour;
    ctx.element = element;
    ctx.mode = "single";
    ctx.tolerance_pct = tolerance;
    ctx.heartbeat = MICROAPP_HEARTBEAT_ENABLED;
    memset(&run, 0, sizeof(run));
    bool ok = false;
    float ceiling = run_ceiling(&ctx, start, tolerance, max_speed, &run, &ok);
    if (!ok) {
        print_error("single", flavour, element, -1);
        return;
    }
    print_result("single", flavour, element, ceiling, &run, true);
}

void microapp_measure_ab(const microapp_flavour_t *flavour)
{
    const float start = (float)CONFIG_MICROAPP_START_SPEED / 10.0f;
    const float tolerance = (float)CONFIG_MICROAPP_TOLERANCE_PCT / 10.0f;
    const float max_speed = (float)CONFIG_MICROAPP_MAX_SPEED / 10.0f;

    ESP_LOGI(TAG, "A/B: Pyramidic then ADF audio_sonic, start=%.1fx tol=%.1f%%",
             start, tolerance);

    /* Rationale: the A/B state lives in .bss, not on the main stack. Measured
     * cause of the classic A/B stack overflow: pyramidic_stream_sizes_t grew by
     * 9 ints, and four embedded copies (2 contexts + 2 runs here) plus the
     * search probe copies pushed the 3584 B main stack past its canary during
     * the first probe. The app runs one measurement at a time, so
     * static state is safe; the fields are assigned per call. */
    static microapp_probe_ctx_t qctx;
    static microapp_run_t qrun;
    static microapp_probe_ctx_t cctx;
    static microapp_run_t crun;
    qctx.flavour = flavour;
    qctx.element = MICROAPP_ELEMENT_PYRAMIDIC;
    qctx.mode = "ab";
    qctx.tolerance_pct = tolerance;
    qctx.heartbeat = MICROAPP_HEARTBEAT_ENABLED;
    memset(&qrun, 0, sizeof(qrun));
    bool qok = false;
    float qceil = run_ceiling(&qctx, start, tolerance, max_speed, &qrun, &qok);
    if (!qok) {
        print_error("ab", flavour, MICROAPP_ELEMENT_PYRAMIDIC, -1);
        return;
    }
    print_result("ab", flavour, MICROAPP_ELEMENT_PYRAMIDIC, qceil, &qrun, false);
    print_bench(MICROAPP_ELEMENT_PYRAMIDIC, &qrun);

    countdown_next(microapp_element_tag(MICROAPP_ELEMENT_ADF_REF));

    cctx.flavour = flavour;
    cctx.element = MICROAPP_ELEMENT_ADF_REF;
    cctx.mode = "ab";
    cctx.tolerance_pct = tolerance;
    cctx.heartbeat = MICROAPP_HEARTBEAT_ENABLED;
    memset(&crun, 0, sizeof(crun));
    bool cok = false;
    float cceil = run_ceiling(&cctx, start, tolerance, max_speed, &crun, &cok);
    if (!cok) {
        if (qrun.has_config) {
            print_config("ab", flavour, MICROAPP_ELEMENT_PYRAMIDIC, &qrun);
        }
        print_error("ab", flavour, MICROAPP_ELEMENT_ADF_REF, -1);
        return;
    }
    print_result("ab", flavour, MICROAPP_ELEMENT_ADF_REF, cceil, &crun, false);
    print_bench(MICROAPP_ELEMENT_ADF_REF, &crun);

    countdown_next("A/B result");

    float ratio = -1.0f;
    if (qrun.full_rtf > 0.0f && crun.full_rtf > 0.0f) {
        ratio = qrun.full_rtf / crun.full_rtf;
    }

    printf("==============================================================\n");
    printf("A/B [A-B] %s %s\n", microapp_codec_tag(flavour->codec),
           flavour->name);
    printf("  Pyramidic ACHIEVED %.3f (asked %.3f)  min heap %uK / largest %uK\n",
           qrun.full_rtf, qrun.target,
           (unsigned)qrun.run_min_heap_kb,
           (unsigned)qrun.run_min_largest_kb);
    printf("  ADF audio_sonic ACHIEVED %.3f (asked %.3f)  min heap %uK / largest %uK\n",
           crun.full_rtf, crun.target,
           (unsigned)crun.run_min_heap_kb,
           (unsigned)crun.run_min_largest_kb);
    printf("  RATIO %.3fx (Pyramidic/ADF audio_sonic)  min-heap %+dK (Pyramidic-ADF audio_sonic)\n",
           ratio,
           (int)qrun.run_min_heap_kb - (int)crun.run_min_heap_kb);
    printf("  flash %s / %dMHz (mode: driver, freq: build)\n",
           microapp_flash_mode_name(), microapp_flash_freq_mhz());
    printf("==============================================================\n");

    printf("MICROAPP_AB {\"schema\":1,\"mode\":\"ab\",\"flavour\":\"%s\","
           "\"codec\":\"%s\",\"nominal_rate\":%d,\"dsp_rate\":%d,"
           "\"path\":\"%s\","
           "\"pyramidic_target\":%.3f,\"pyramidic_ceiling\":%.3f,"
           "\"pyramidic_full_rtf\":%.3f,"
           "\"adf_target\":%.3f,\"adf_ceiling\":%.3f,"
           "\"adf_full_rtf\":%.3f,\"ratio\":%.3f,"
           "\"pyramidic_min_heap_kb\":%u,"
           "\"pyramidic_min_largest_kb\":%u,"
           "\"build\":\"%s\"}\n",
           flavour->name, microapp_codec_name(flavour->codec),
           flavour->nominal_rate, flavour->dsp_rate,
           microapp_path_id(flavour->dsp_rate),
           qrun.target, qceil, qrun.full_rtf,
           crun.target, cceil, crun.full_rtf, ratio,
           (unsigned)qrun.run_min_heap_kb,
           (unsigned)qrun.run_min_largest_kb,
           microapp_build_sha8());

    /* Rationale: one CONFIG for the whole A/B run, after the verdict. Both
     * legs share flavour geometry; the Pyramidic snapshot carries the run (the
     * ADF leg has no Pyramidic stream, and its heap merely continues the
     * decay). Per-leg printing doubled the scrollback for this. */
    if (qrun.has_config) {
        print_config("ab", flavour, MICROAPP_ELEMENT_PYRAMIDIC, &qrun);
    }
}

/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef PYRAMIDIC_BENCH_H
#define PYRAMIDIC_BENCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Pyramidic bench — the reusable measurement component.
 *
 * Rationale: the bench is deliberately separate from the element and the app.
 * It owns the measurement discipline (ceiling search, accounting, report) and
 * nothing else; the app embeds it and the PC harness uses the same portable
 * core. The ESP-only pipeline discovery and PMU live behind ESP_PLATFORM so
 * the portable core compiles unchanged on a host.
 */

typedef enum {
    PYRAMIDIC_BENCH_OK = 0,
    PYRAMIDIC_BENCH_ERR_ARG = -1,
    PYRAMIDIC_BENCH_ERR_NOMEM = -2,
    PYRAMIDIC_BENCH_ERR_STREAM = -3,
    PYRAMIDIC_BENCH_ERR_OUTPUT = -4,
    PYRAMIDIC_BENCH_ERR_UNSUPPORTED = -5,
} pyramidic_bench_status_t;

typedef struct {
    uint32_t sample_rate;
    int channels;
    float speed;
    float pitch;
    /*
     * Frames per write (per channel). Zero selects the stock CLI chunk:
     * 2048 / channels. Keep this explicit: the golden-equivalence gate is
     * sensitive to the write cadence, so the bench must state it.
     */
    uint32_t chunk_frames;
} pyramidic_bench_config_t;

#define PYRAMIDIC_BENCH_DEFAULT_CONFIG()                                           \
    {                                                                          \
        .sample_rate = 44100, .channels = 2, .speed = 1.0f, .pitch = 1.0f,     \
        .chunk_frames = 0                                                      \
    }

/*
 * Deterministic accounting for one offline run.
 *
 * Rationale: RTF is a measurement, not a golden. These counters and the FNV-1a
 * digest of the (input, output) cadence are reproducible across hosts and are
 * what the golden-equivalence gate compares. The output MD5 is checked
 * separately against the reference baseline.
 */
typedef struct {
    uint64_t input_frames;
    uint64_t output_frames;
    uint32_t write_calls;
    uint32_t read_calls;
    uint32_t flush_calls;
    uint32_t chunk_calls;
    uint32_t accounting_hash;
    int64_t wall_us;
    float rtf;
} pyramidic_bench_result_t;

/*
 * Process interleaved PCM through a fresh Pyramidic stream using the stock CLI
 * cadence. The caller owns both buffers. output_capacity_frames is per
 * channel; PYRAMIDIC_BENCH_ERR_OUTPUT means it was too small.
 *
 * Rationale: this is the bench's portable self-check path. It is intentionally
 * the same write/drain shape as the published CLI so an output hash can be
 * compared bit-for-bit without a second DSP implementation.
 */
int pyramidic_bench_run_offline(const short *input, size_t input_frames,
                            short *output, size_t output_capacity_frames,
                            const pyramidic_bench_config_t *config,
                            pyramidic_bench_result_t *result);

/*
 * Probe callback used by the ceiling search. It must run one measured
 * iteration at target_speed and report the achieved RTF. was_full_run tells the
 * search whether the probe was a promoted full run or a windowed probe.
 */
typedef int (*pyramidic_bench_probe_fn)(void *ctx, float target_speed,
                                    float *achieved_rtf, bool *was_full_run);

/*
 * Rising-then-binary ceiling search, following the established decision points:
 * rise in 1.0x steps while inside tolerance, then converge with a 5 s window
 * and promote successful downward probes to full runs. RTF is returned as the
 * measurement; it is never compared as a golden.
 *
 * status is set to PYRAMIDIC_BENCH_OK on success or an error code on failure.
 */
float pyramidic_bench_find_ceiling(pyramidic_bench_probe_fn probe, void *ctx,
                               float start_speed, float tolerance_pct,
                               float max_speed, int *status);

/*
 * Format one machine-readable report line. The line is stable JSON so logs can
 * be parsed without a private transport.
 */
int pyramidic_bench_format_report(const pyramidic_bench_result_t *result,
                              const char *tag, char *buffer, size_t capacity);

/* ------------------------------------------------------------------------- */
/* ESP-only integration                                                      */
/* ------------------------------------------------------------------------- */
#ifdef ESP_PLATFORM

#include "audio_pipeline.h"

typedef struct {
    bool element_present;
    bool source_decoder_shared;
    bool decoder_element_shared;
    bool element_sink_shared;
    size_t source_decoder_size;
    size_t decoder_element_size;
    size_t element_sink_size;
} pyramidic_bench_topology_t;

/*
 * Discover the public pipeline by tag and verify ring-buffer sharing. The
 * bench does not assume any internal element handles exist: the tags are
 * the app's public wiring contract.
 */
int pyramidic_bench_discover_topology(audio_pipeline_handle_t pipeline,
                                  pyramidic_bench_topology_t *topology);
bool pyramidic_bench_topology_is_wired(const pyramidic_bench_topology_t *topology);
void pyramidic_bench_log_topology(const pyramidic_bench_topology_t *topology);

/* Heartbeat: disabled by default; the app decides whether to enable it. */
void pyramidic_bench_heartbeat_init(bool enabled, uint32_t interval_ms);
bool pyramidic_bench_heartbeat_tick(int64_t now_us, float rtf, uint32_t sink_bytes);

/*
 * Optional PMU stall counting. Compiled only on Xtensa; on other targets these
 * return PYRAMIDIC_BENCH_ERR_UNSUPPORTED. The caller starts it explicitly, so the
 * default is off.
 */
int pyramidic_bench_pmu_start(void);
uint32_t pyramidic_bench_pmu_stop(void);
float pyramidic_bench_pmu_stall_ratio(uint32_t stalls, uint64_t wall_us);
/* Boot-only sanity check: counts cycles over a short spin, logs PMU ALIVE/DEAD,
 * then re-arms the I-stall counter. No effect on the search or results. */
void pyramidic_bench_pmu_selftest(void);

#endif /* ESP_PLATFORM */

#ifdef __cplusplus
}
#endif

#endif /* PYRAMIDIC_BENCH_H */

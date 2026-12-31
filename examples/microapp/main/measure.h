/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef MICROAPP_MEASURE_H
#define MICROAPP_MEASURE_H

#include <stdbool.h>
#include <stdint.h>

#include "media.h"
#include "pipeline.h"
#include "pyramidic_element.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float target;
    float window_rtf;
    float full_rtf;
    bool was_full;
    bool music_info_seen;
    int decoded_rate;
    int decoded_channels;
    int decoded_bits;
    uint64_t decoder_frames;
    uint32_t sink_bytes;
    uint32_t window_bytes;
    int64_t wall_us;
    int64_t window_us;
    int rc;
    /* Rationale: CONFIG-at-leg-end needs at-open numbers (the stream is long
     * destroyed by results time). Snapshot the live core geometry plus heap
     * at run start; print_config emits them just before the RESULT. */
    pyramidic_stream_sizes_t run_core;
    uint32_t run_heap_kb;
    uint32_t run_largest_kb;
    /* Rationale: per-run minima sampled once per second (the position poll
     * stays at 10 ms), not the open-time snapshot above. "min heap" is the
     * lowest free-heap reading during the run; "min largest" is the lowest
     * largest-free-block reading, which is the fragmentation-sensitive
     * companion. A/B compares them next to the speed ratio. */
    uint32_t run_min_heap_kb;
    uint32_t run_min_largest_kb;
    /* True once the core snapshot above went live (stream opened in the
     * element task). Heap pair is taken at run start regardless. Failed legs
     * print CONFIG from the snapshot when set; runs that died before the
     * stream opened print nothing. */
    bool has_config;
} microapp_run_t;

typedef struct {
    const microapp_flavour_t *flavour;
    microapp_element_t element;
    const char *mode;
    float tolerance_pct;
    bool heartbeat;
    float last_target;
    bool last_failed;
    float last_full_target;
    float last_full_rtf;
    microapp_run_t last_full_run;
    /* Search narration: rising (+1.0x steps) until the first failed window,
     * then binary convergence. The bench owns the math; the app owns the log. */
    int probe_index;
    bool binary_phase;
} microapp_probe_ctx_t;

/* One measured pipeline run: 5 s window probe, or a full run when full=true. */
int microapp_run_once(microapp_probe_ctx_t *ctx, float target, bool full,
                      microapp_run_t *out);

const char *microapp_build_sha8(void);
void microapp_measure_single(const microapp_flavour_t *flavour,
                             microapp_element_t element);
void microapp_measure_ab(const microapp_flavour_t *flavour);


#ifdef __cplusplus
}
#endif

#endif

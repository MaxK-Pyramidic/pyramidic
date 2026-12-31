/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef _PYRAMIDIC_ELEMENT_H_
#define _PYRAMIDIC_ELEMENT_H_

/* Pyramidic element public API: configuration, lifecycle, live knob setters, and
the stream-geometry snapshot. The public C API is pyramidic.h; this header is the ESP-IDF/ADF element API. */

#include <stdbool.h>
#include "esp_err.h"
#include "audio_element.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PYRAMIDIC_VERSION
#define PYRAMIDIC_VERSION "1.0.0"
#endif

/* Element task defaults (stack, priority, core) and the ADF output ring size
(conservative defaults; no separate high-water sweep record in-repo). Pipelines
that set their own task shape override these; a zero stack selects the stack
default. */
#define PYRAMIDIC_ELEMENT_TASK_STACK          (4 * 1024)
#define PYRAMIDIC_ELEMENT_TASK_PRIO           5
#define PYRAMIDIC_ELEMENT_TASK_CORE           0
#define PYRAMIDIC_ELEMENT_RINGBUFFER_SIZE     (8 * 1024)

/**
 * @brief Pyramidic Element configuration
 *
 * Rationale: the element keeps its own field names, while the upstream
 * audio_sonic fields are mirrored below so a pipeline migration is a field
 * mapping rather than a rewrite. The public C API is pyramidic.h; this header
 * is the ESP-IDF/ADF element API.
 */
typedef struct {
    int sample_rate;
    int channels;
    float speed;
    float pitch;
    int skip_factor;   /* Deprecated stub: no corresponding core API in v1. */
    int step_factor;   /* Deprecated stub: no corresponding core API in v1. */
    int task_core;
    int task_prio;
    int out_rb_size;
    int task_stack;    /* Mirrors audio_sonic; 0 => PYRAMIDIC_ELEMENT_TASK_STACK. */
    bool stack_in_ext; /* Mirrors audio_sonic. */
    int resample_linear_interpolate; /* Mirrors audio_sonic; ignored (resampler evicted). */
    int feed_ring_bytes; /* decoder->element ring size; reported only, sizes no buffer */
} pyramidic_element_cfg_t;

/* Defaults cover a direct init/open without set_info: a decoder-driven
pipeline overwrites rate/channels before open. skip/step (31/21) are inert
stubs mirroring upstream audio_sonic defaults; feed_ring_bytes matches
PYRAMIDIC_ELEMENT_RINGBUFFER_SIZE. */
#define DEFAULT_PYRAMIDIC_ELEMENT_CONFIG() {    \
    .sample_rate = 44100,                   \
    .channels = 2,                          \
    .speed = 1.0f,                          \
    .pitch = 1.0f,                          \
    .skip_factor = 31,                      \
    .step_factor = 21,                      \
    .task_core = PYRAMIDIC_ELEMENT_TASK_CORE,   \
    .task_prio = PYRAMIDIC_ELEMENT_TASK_PRIO,   \
    .out_rb_size = PYRAMIDIC_ELEMENT_RINGBUFFER_SIZE, \
    .task_stack = PYRAMIDIC_ELEMENT_TASK_STACK, \
    .stack_in_ext = false,                  \
    .resample_linear_interpolate = 0,       \
    .feed_ring_bytes = 8192,                \
}

/** @brief Create an Audio Element handle that changes playback speed without
changing pitch
@param config The configuration
@return The audio element handle
*/
audio_element_handle_t pyramidic_element_init(pyramidic_element_cfg_t *config);

/** @brief Set the stream sample rate and channel count.
Rationale: decoder-driven ADF pipelines report their format after the element
is created, so the element must accept it before open; a live rate/channel
change recreates the engine and drops in-flight audio.
@return ESP_OK on success, ESP_ERR_INVALID_ARG for null handle or out-of-range
rate/channel, ESP_ERR_INVALID_STATE if element data is missing, ESP_ERR_NO_MEM
if stream recreation fails.
*/
esp_err_t pyramidic_element_set_info(audio_element_handle_t self, int rate, int ch);

/** @brief Set pitch and speed.
Rationale: Pyramidic 1.0.0 does not implement pitch shifting: the pitch
argument is accepted for ADF compatibility (window [0.2, 4.0]) and clamped to
1.0. Speed is applied immediately when the stream is open. A non-positive
argument leaves that value unchanged. The accepted speed range is
[pyramidic_element_get_min_speed(), pyramidic_element_get_max_speed()].
@return ESP_OK on success, ESP_ERR_INVALID_ARG for null handle or out-of-range
pitch/speed, ESP_ERR_INVALID_STATE if element data is missing.
*/
esp_err_t pyramidic_element_set_pitch_and_speed_info(audio_element_handle_t self,
                                                  float pitch, float speed);

/** @brief Element speed contract (read-only).
Rationale: the element shares the unified core floor, 0.1x
(PYRAMIDIC_MIN_SPEED), so all surfaces accept the same speed range. The
ceiling is the core cap, returned by pyramidicGetMaxSpeed() (64x); the
upstream reference 20x is not the release cap. The setter guard enforces
this pair; the caller's search policy queries the same pair instead of
restating the numbers.
*/
float pyramidic_element_get_min_speed(void);
float pyramidic_element_get_max_speed(void);

/** @brief Live core buffer geometry, in bytes unless noted.
Rationale: machine-readable memory truth for the caller's close-time machine line (the
caller needs the exact ask, not inference). Values are live while the stream is
open; after close the last live snapshot is returned so the run's page
high-water survives EOF; all zeros before the first open or for a null handle.
Direct-feed counters and paged geometry.
*/
typedef struct {
    int max_required_frames; // W
    int input_bytes;         // logical capacity (capPages x page frames)
    int output_bytes;        // initial page capacity (start pages x page)
    int skip3_bytes;
    int skipn_bytes;
    int budget_frames;       // output budget in frames (one W)
    int grid_snap;           // advance-regulation grid modulus
    /* Paged input geometry (live values from the stream). */
    int input_page_bytes;    // one page, bytes
    int input_page_frames;   // one page, frames
    int input_pages_cfg;     // PYRAMIDIC_INPUT_RESERVE_PAGES
    int input_pages_cap;     // logical pages (input_bytes / page bytes)
    int input_pages_alloc;   // data pages allocated (cap + spare)
    int input_pages_high;    // queued-page high-water
    /* Paged output (live values from the stream). */
    int output_page_frames;  // one page, frames
    int output_page_bytes;   // one page, bytes
    int output_start_pages;  // pre-allocated at open
    int output_max_pages;    // 0 = grow freely
    int output_pages_high;   // page high-water
    int output_pages_alloc;  // pages allocated over the run
    /* Direct feed (element counters; wait/mode are compile-time knobs). */
    int feed_wait_ms;        // ADF read timeout, ms
    int feed_mode;           // compile-time tick shape
    int feed_calls;          // audio_element_input calls
    int feed_bytes;          // frames committed to the core, bytes
    int feed_dry;            // zero-commit bursts
    int feed_max_burst;      // largest burst, frames
} pyramidic_stream_sizes_t;

/** @brief Retrieve live or close-time cached core buffer geometry and feed counters.
@param self Element handle (NULL writes zeros to *out and returns ESP_OK).
@param out Destination geometry struct (must be non-NULL).
@return ESP_OK on success, ESP_ERR_INVALID_ARG if out is NULL.
*/
esp_err_t pyramidic_element_stream_sizes(audio_element_handle_t self,
                                     pyramidic_stream_sizes_t *out);

#ifdef __cplusplus
}
#endif

#endif

/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#include "pyramidic_bench.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pyramidic_internal.h"

#ifdef ESP_PLATFORM
#include "esp_timer.h"
#else
#include <time.h>
#endif

/* Rationale: FNV-1a is tiny, dependency-free and stable across hosts; the
 * accounting digest does not need cryptographic strength. */
#define PYRAMIDIC_BENCH_FNV_OFFSET 2166136261u
#define PYRAMIDIC_BENCH_FNV_PRIME 16777619u

static uint32_t bench_fnv_u32(uint32_t hash, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        hash ^= (value >> (i * 8)) & 0xFFu;
        hash *= PYRAMIDIC_BENCH_FNV_PRIME;
    }
    return hash;
}

static int64_t bench_now_us(void)
{
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000LL;
#endif
}

static bool bench_config_valid(const pyramidic_bench_config_t *config)
{
    return config != NULL && config->sample_rate > 0 &&
           (config->channels == 1 || config->channels == 2) &&
           config->speed > 0.0f && config->pitch > 0.0f;
}

int pyramidic_bench_run_offline(const short *input, size_t input_frames,
                            short *output, size_t output_capacity_frames,
                            const pyramidic_bench_config_t *config,
                            pyramidic_bench_result_t *result)
{
    if (input == NULL || output == NULL || result == NULL ||
        !bench_config_valid(config)) {
        return PYRAMIDIC_BENCH_ERR_ARG;
    }

    memset(result, 0, sizeof(*result));

    uint32_t chunk = config->chunk_frames;
    if (chunk == 0) {
        chunk = 2048u / (uint32_t)config->channels;
    }
    if (chunk == 0) {
        chunk = 1;
    }

    pyramidicStream stream = pyramidicCreateStream((int)config->sample_rate,
                                           config->channels);
    if (stream == NULL) {
        return PYRAMIDIC_BENCH_ERR_STREAM;
    }

    pyramidicSetSpeed(stream, config->speed);
    pyramidicSetPitch(stream, config->pitch);
    pyramidicSetVolume(stream, 1.0f);
    pyramidicSetQuality(stream, 0);

    uint32_t hash = PYRAMIDIC_BENCH_FNV_OFFSET;
    size_t in_pos = 0;
    size_t out_pos = 0;
    bool flushed = false;
    int rc = PYRAMIDIC_BENCH_OK;
    int64_t start_us = bench_now_us();

    for (;;) {
        size_t frames_in = input_frames - in_pos;
        if (frames_in > chunk) {
            frames_in = chunk;
        }

        if (frames_in > 0) {
            if (!pyramidicWriteShortToStream(stream,
                                         input + in_pos * config->channels,
                                         (int)frames_in)) {
                rc = PYRAMIDIC_BENCH_ERR_STREAM;
                break;
            }
            in_pos += frames_in;
            result->write_calls++;
        } else {
            if (!flushed) {
                pyramidicFlushStream(stream);
                flushed = true;
                result->flush_calls++;
            }
        }

        uint32_t frames_out = 0;
        for (;;) {
            size_t room = output_capacity_frames - out_pos;
            if (room == 0) {
                rc = PYRAMIDIC_BENCH_ERR_OUTPUT;
                break;
            }
            size_t want = chunk;
            if (want > room) {
                want = room;
            }
            int got = pyramidicReadShortFromStream(
                stream, output + out_pos * config->channels, (int)want);
            if (got <= 0) {
                break;
            }
            out_pos += (size_t)got;
            frames_out += (uint32_t)got;
            result->read_calls++;
        }
        if (rc != PYRAMIDIC_BENCH_OK) {
            break;
        }

        hash = bench_fnv_u32(hash, (uint32_t)frames_in);
        hash = bench_fnv_u32(hash, frames_out);
        result->chunk_calls++;

        if (frames_in == 0) {
            break;
        }
    }

    result->wall_us = bench_now_us() - start_us;
    if (result->wall_us < 0) {
        result->wall_us = 0;
    }
    result->input_frames = in_pos;
    result->output_frames = out_pos;

    if (rc == PYRAMIDIC_BENCH_OK) {
        result->accounting_hash = hash;
        if (result->wall_us > 0) {
            float output_seconds = (float)out_pos / (float)config->sample_rate;
            float wall_seconds = (float)result->wall_us / 1000000.0f;
            result->rtf = output_seconds * config->speed / wall_seconds;
        }
    }

    pyramidicDestroyStream(stream);
    return rc;
}

static float bench_clamp_speed(float speed, float max_speed)
{
    if (speed < 0.1f) {
        return 0.1f;
    }
    if (max_speed > 0.0f && speed > max_speed) {
        return max_speed;
    }
    return speed;
}

float pyramidic_bench_find_ceiling(pyramidic_bench_probe_fn probe, void *ctx,
                               float start_speed, float tolerance_pct,
                               float max_speed, int *status)
{
    if (status != NULL) {
        *status = PYRAMIDIC_BENCH_ERR_ARG;
    }
    if (probe == NULL || start_speed <= 0.0f || tolerance_pct < 0.0f ||
        tolerance_pct >= 100.0f) {
        return -1.0f;
    }
    if (max_speed <= 0.0f) {
        max_speed = start_speed + 32.0f;
    }

    bool rising = true;
    float current = start_speed;
    float upper = max_speed;

    /* Rationale: bounded search. The manual loop is intentionally unbounded
     * because a human watches it; a shipped component must fail closed.
     * The cap is always probed: a rising step that would overshoot max_speed
     * clamps to max_speed and runs it, and max_speed is returned only after
     * that probe itself succeeds. A failed cap probe enters narrowing with
     * upper = max_speed so the search still brackets the real ceiling. */
    for (int iteration = 0; iteration < 64; iteration++) {
        float achieved = 0.0f;
        bool was_full = false;
        int prc = probe(ctx, current, &achieved, &was_full);
        if (prc != PYRAMIDIC_BENCH_OK) {
            if (status != NULL) {
                *status = prc;
            }
            return -1.0f;
        }

        float threshold = current * (1.0f - tolerance_pct / 100.0f);
        bool success = achieved >= threshold;

        if (rising) {
            if (success) {
                if (current < max_speed && current + 1.0f > max_speed) {
                    current = max_speed;
                    continue;
                }
                if (current >= max_speed) {
                    if (status != NULL) {
                        *status = PYRAMIDIC_BENCH_OK;
                    }
                    return max_speed;
                }
                current += 1.0f;
            } else {
                upper = current;
                rising = false;
                current = bench_clamp_speed((current + achieved) / 2.0f,
                                           max_speed);
            }
        } else if (was_full) {
            if (success) {
                if (status != NULL) {
                    *status = PYRAMIDIC_BENCH_OK;
                }
                return current;
            }
            upper = current;
            current = bench_clamp_speed((current + achieved) / 2.0f,
                                        max_speed);
        } else if (success) {
            current = bench_clamp_speed((current + upper) / 2.0f, max_speed);
        } else {
            upper = current;
            current = bench_clamp_speed((current + achieved) / 2.0f,
                                        max_speed);
        }
    }

    if (status != NULL) {
        *status = PYRAMIDIC_BENCH_ERR_STREAM;
    }
    return -1.0f;
}

int pyramidic_bench_format_report(const pyramidic_bench_result_t *result,
                              const char *tag, char *buffer, size_t capacity)
{
    if (result == NULL || buffer == NULL || capacity == 0) {
        return PYRAMIDIC_BENCH_ERR_ARG;
    }

    const char *safe_tag = tag != NULL ? tag : "bench";
    int written = snprintf(
        buffer, capacity,
        "PYRAMIDIC_BENCH:{\"tag\":\"%s\",\"in_frames\":%" PRIu64
        ",\"out_frames\":%" PRIu64 ",\"write_calls\":%" PRIu32
        ",\"read_calls\":%" PRIu32 ",\"flush_calls\":%" PRIu32
        ",\"chunk_calls\":%" PRIu32 ",\"accounting\":%" PRIu32
        ",\"wall_us\":%" PRId64 ",\"rtf\":%.3f}",
        safe_tag, result->input_frames, result->output_frames,
        result->write_calls, result->read_calls, result->flush_calls,
        result->chunk_calls, result->accounting_hash, result->wall_us,
        result->rtf);
    if (written < 0 || (size_t)written >= capacity) {
        return PYRAMIDIC_BENCH_ERR_OUTPUT;
    }
    return PYRAMIDIC_BENCH_OK;
}

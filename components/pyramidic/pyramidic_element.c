/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pyramidic ADF element: audio time-stretcher wrapper over the core stream —
direct paged feed from the decoder ring, process/drain ticks, EOF flush, and
close-time geometry/feed logs. */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "audio_element.h"
#include "pyramidic_element.h"
#include "pyramidic_internal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "PYRAMIDIC_EL";

/* Rationale: the element owns no input staging buffer: it reads the decoder
ring straight into the core's paged input, topping free space to capacity
whenever the core is short. PYRAMIDIC_ELEMENT_FEED_MODE selects the tick shape:
0 = simple (fill, then the full feed/process/drain loop), 1 = atomic (fill,
then one process + one drain; the shipped default).
PYRAMIDIC_ELEMENT_FEED_WAIT_MS is the ADF input-read timeout (10 ms = 1 tick at
100 Hz FreeRTOS; empirically calibrated, no retained local sweep record; 0 =
non-blocking). The input page/reserve defaults live in pyramidic_internal.h;
the element has no local fallback. */
#ifndef PYRAMIDIC_ELEMENT_FEED_WAIT_MS
#define PYRAMIDIC_ELEMENT_FEED_WAIT_MS 10
#endif
#ifndef PYRAMIDIC_ELEMENT_FEED_MODE
#define PYRAMIDIC_ELEMENT_FEED_MODE 1
#endif

/* Rationale: the element accepts the core's rate range (1 kHz-500 kHz,
PYRAMIDIC_MIN_SAMPLE_RATE/PYRAMIDIC_MAX_SAMPLE_RATE). The shipped and
validated envelope is 8-96 kHz (the shipped configurations and validated
listening envelope); rates outside that envelope are accepted by contract but
are not claimed. init/open/set_info reject values outside the core range
instead of letting the core clamp them silently. */
#define PYRAMIDIC_ELEMENT_MIN_RATE PYRAMIDIC_MIN_SAMPLE_RATE
#define PYRAMIDIC_ELEMENT_MAX_RATE PYRAMIDIC_MAX_SAMPLE_RATE

/* Rationale: the accepted pitch window mirrors the upstream ADF audio_sonic
element for API compatibility. Pyramidic 1.0.0 has no pitch shifting: every
accepted pitch is clamped to 1.0, and values outside the window are rejected. */
#define PYRAMIDIC_ELEMENT_MIN_PITCH 0.2f
#define PYRAMIDIC_ELEMENT_MAX_PITCH 4.0f

/* Rationale: the element shares the unified core speed floor, 0.1x
(PYRAMIDIC_MIN_SPEED), so the element, core, and PC accept the same range.
The ceiling is not restated here; pyramidic_element_get_max_speed() asks the
core getter, so the release cap (64x) has one home. */
#define PYRAMIDIC_ELEMENT_MIN_SPEED PYRAMIDIC_MIN_SPEED

/* Rationale: wedge trip times (safety only, not a buffering layer). Once input
has arrived, 30 s of unbroken process failures ends the run loudly via
AEL_IO_FAIL; a live alloc failure shortens the trip to 5 s. Dry pre-start ticks
never trip. Guards, not measured thresholds. ("UNARMED" in the macro name is
historical; this trip still requires fed input.) */
#ifndef PYRAMIDIC_ELEMENT_FAIL_UNARMED_TRIP_MS
#define PYRAMIDIC_ELEMENT_FAIL_UNARMED_TRIP_MS (30000)
#endif
#ifndef PYRAMIDIC_ELEMENT_FAIL_ALLOC_TRIP_MS
#define PYRAMIDIC_ELEMENT_FAIL_ALLOC_TRIP_MS (5000)
#endif

typedef struct {
    pyramidicStream stream;
    pyramidic_element_cfg_t config;
    uint32_t process_count;  // heartbeat cadence counter: one line every 256 ticks
    /* Direct feed: the decoder ring is read straight into the core tail page.
    A non-frame-aligned ring return parks up to frame_bytes-1 bytes in carry;
    the next read completes the frame. Counters feed the close-time PYRAMIDIC_FEED
    line and the caller's close-time report line. */
    int feed_eof;            // decoder ring reported done
    int flush_done;          // element-fed EOF flush completed
    uint8_t carry[4];        // < one frame: 2 ch x 16-bit = 4 B
    int carry_len;
    uint32_t feed_calls;     // audio_element_input calls
    uint32_t feed_bytes;     // bytes committed into the core input
    uint32_t feed_dry;       // feed bursts that committed zero frames
    int feed_max_burst;      // max frames committed in one burst
    /* Rationale: the element closes at EOF, before the calling app prints its
    close-time report line. Cache the live geometry at close so the calling app
    can report the run's final page high-water/allocations, not the open-time
    state. */
    bool have_last_sizes;
    pyramidic_stream_sizes_t last_sizes;
    /* Rationale: prefetch failure accounting. fail_streak counts consecutive
    process-fail ticks; fail_streak_ms marks the streak start and fail_log_ms
    the last 5 s summary. Dry pre-start ticks cannot trip because the live trips
    require fed input. fail_logged gates the once-per-open anatomy line. */
    uint32_t fail_streak;
    uint32_t fail_total;
    uint32_t fail_streak_ms; // streak start, esp_log_timestamp
    uint32_t fail_log_ms;    // last 5 s summary
    uint32_t fed_total;      // cumulative fed bytes this open
    bool fail_logged;
    bool fail_last;
} pyramidic_t;

static void pyramidic_fill_sizes(const pyramidic_t *pyramidic, pyramidic_stream_sizes_t *out);

/* Rationale: exec-truth label from the shared band predicate — the same
switch the DSP search uses, so the log cannot drift from reality. LOW8 is
the below-8 kHz fine band; LOW20 groups the 8-<22.05 kHz low-rate ladder;
PYRAMID covers all >=22.05 kHz rates. */
static const char *pyramidic_band_label(int rate)
{
    switch (pyramidicSearchBand(rate)) {
        case PYRAMIDIC_SEARCH_PYRAMID:
            return "PYRAMID";
        case PYRAMIDIC_SEARCH_FINE_ONLY:
            return "LOW8";
        case PYRAMIDIC_SEARCH_PYR2:
        case PYRAMIDIC_SEARCH_PYR3:
        case PYRAMIDIC_SEARCH_PYR4:
            return "LOW20";
        default:
            return "PYRAMID";
    }
}

/* Rationale: reject rates outside the element contract before they reach the
core, which is documented wider. */
static bool pyramidic_valid_rate(int rate)
{
    return rate >= PYRAMIDIC_ELEMENT_MIN_RATE && rate <= PYRAMIDIC_ELEMENT_MAX_RATE;
}

/* Rationale: the core supports mono and stereo only. */
static bool pyramidic_valid_channels(int ch)
{
    return ch == 1 || ch == 2;
}

/* Rationale: apply the runtime policy to a freshly created stream in one
place. Open and the rate/channel recreate path must agree: speed, unity
pitch, one-window output budget, and a cleared feed/failure state. */
static void pyramidic_configure_stream(pyramidic_t *pyramidic)
{
    pyramidicSetSpeed(pyramidic->stream, pyramidic->config.speed);
    /* Rationale: v1 is time-stretching only; pitch shifting is not a feature.
    The setter and config both clamp pitch to unity, so apply the same truth
    here. */
    pyramidicSetPitch(pyramidic->stream, 1.0f);

    /* Rationale: the element never grows the core input; the budget is one
    window (W), so each process pass emits at most one window and the drain
    cycle empties it before the next pass. Also supplies the output cap used by
    compactMode (enabled automatically on stereo >48 kHz per
    pyramidicIsCompactMode()). */
    pyramidic->stream->outputBudget = pyramidic->stream->maxRequired;

    pyramidic->feed_eof = 0;
    pyramidic->flush_done = 0;
    pyramidic->carry_len = 0;
    memset(pyramidic->carry, 0, sizeof(pyramidic->carry));
    pyramidic->feed_calls = 0;
    pyramidic->feed_bytes = 0;
    pyramidic->feed_dry = 0;
    pyramidic->feed_max_burst = 0;
    pyramidic->have_last_sizes = false;
    memset(&pyramidic->last_sizes, 0, sizeof(pyramidic->last_sizes));
    pyramidic->fail_streak = 0;
    pyramidic->fail_total = 0;
    pyramidic->fail_streak_ms = 0;
    pyramidic->fail_log_ms = 0;
    pyramidic->fail_logged = false;
    pyramidic->fail_last = false;
    pyramidic->fed_total = 0;
}

/* Rationale: map the core failure codes to short stage names so a log line is
readable without the core header. */
static const char *pyramidic_fail_label(int code)
{
    switch (code) {
        case PYRAMIDIC_FAIL_NULL_BUFS: return "null-bufs";
        case PYRAMIDIC_FAIL_PRESIZE_OUT: return "presize-out";
        case PYRAMIDIC_FAIL_CHANGE_MONO: return "change-mono";
        case PYRAMIDIC_FAIL_CHANGE_STEREO: return "change-stereo";
        case PYRAMIDIC_FAIL_COPY_OUT: return "copy-out";
        case PYRAMIDIC_FAIL_GROW_OUT: return "grow-out";
        case PYRAMIDIC_FAIL_GROW_IN: return "grow-in";
        default: return "unknown";
    }
}

/* Rationale: granular process-failure log (safety). Full anatomy once per
open, quiet while the run never received input (dry pre-start ticks are
expected, not news), and a one-line summary at most every 5 s after. */
static void pyramidic_log_process_fail(pyramidic_t *pyramidic)
{
    /* A dead stream reports as null-bufs. */
    int code = (pyramidic->stream != NULL) ? pyramidic->stream->lastFailCode
                                       : PYRAMIDIC_FAIL_NULL_BUFS;
    uint32_t now = esp_log_timestamp();  // monotonic ms clock for the streak and summary windows
    pyramidic->fail_total++;  // open-lifetime count, reported in the summary
    pyramidic->fail_last = true;  // tells _pyramidic_process this tick failed (streak reset gate)
    if (pyramidic->fail_streak == 0) {
        pyramidic->fail_streak_ms = now;  // first fail of a new streak: start the wedge clock
    }
    pyramidic->fail_streak++;  // consecutive fail ticks drive the wedge guard

    bool fed = pyramidic->fed_total > 0 ||
               (pyramidic->stream != NULL &&
                pyramidicInputBacklog(pyramidic->stream) > 0);  // input pending: not a dry tick
    if (!pyramidic->fail_logged) {
        pyramidic->fail_logged = true;  // anatomy is once per open
        pyramidic->fail_log_ms = now;
        ESP_LOGE(TAG,
                 "process fail #1: stage=%s backlog=%d free=%d eof=%d "
                 "fed_total=%u inSize=%d outSize=%d cap=%d heap=%uK "
                 "largest=%uK",
                 pyramidic_fail_label(code),
                 (pyramidic->stream != NULL)
                     ? pyramidicInputBacklog(pyramidic->stream) : -1,
                 (pyramidic->stream != NULL)
                     ? (pyramidic->stream->inputBufferSize -
                        pyramidicInputBacklog(pyramidic->stream)) : -1,
                 pyramidic->feed_eof,
                 (unsigned)pyramidic->fed_total,
                 (pyramidic->stream != NULL) ? pyramidic->stream->inputBufferSize : -1,
                 (pyramidic->stream != NULL) ? pyramidic->stream->outputBufferSize : -1,
                 (pyramidic->stream != NULL) ? pyramidic->stream->outputBudget : -1,
                 (unsigned)(esp_get_free_heap_size() / 1024u),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) /
                            1024u));
        return;
    }
    if (!fed) {  // nothing arrived yet: keep it verbose-level
        /* Dry ticks before any input arrived: expected at open, not news. */
        ESP_LOGV(TAG, "process fail (dry): stage=%s streak=%u",
                 pyramidic_fail_label(code), (unsigned)pyramidic->fail_streak);
        return;
    }
    /* Summary cadence: one line per 5 s keeps a persistent failure visible
    without flooding the UART. */
    if (now - pyramidic->fail_log_ms >= 5000u) {
        pyramidic->fail_log_ms = now;  // arm the next 5 s summary
        ESP_LOGE(TAG,
                 "process failing: stage=%s streak=%u total=%u backlog=%d "
                 "heap=%uK largest=%uK",
                 pyramidic_fail_label(code), (unsigned)pyramidic->fail_streak,
                 (unsigned)pyramidic->fail_total,
                 (pyramidic->stream != NULL)
                     ? pyramidicInputBacklog(pyramidic->stream) : -1,
                 (unsigned)(esp_get_free_heap_size() / 1024u),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) /
                            1024u));
    }
}

/* Rationale: zero-copy feed burst. Read the decoder ring straight into the
core's tail page via the write view, commit whole frames, and stop at the
capacity target, ring dry, EOF, or one partial read (at most one wait per
burst). A non-frame-aligned return is carried across reads
(<= frame_bytes-1). */
static int direct_feed(audio_element_handle_t self, pyramidic_t *pyramidic, int target)
{
    pyramidicStream st = pyramidic->stream;
    int frame_bytes = (int)sizeof(short) * st->numChannels;
    int fed_frames = 0;

    while (!pyramidic->feed_eof) {
        int backlog = pyramidicInputBacklog(st);
        int want_frames = target - backlog;
        short *ptr = NULL;
        int room = 0;
        int want_bytes;
        int r;
        if (want_frames <= 0) break;
        if (!pyramidicInputPagesWriteView(st, want_frames, &ptr, &room) ||
            room <= 0 || ptr == NULL) {
            break;
        }
        want_bytes = room * frame_bytes;
        if (pyramidic->carry_len > 0) {
            /* No room for the carry plus a first new byte. */
            if (want_bytes <= pyramidic->carry_len) break;
            memcpy(ptr, pyramidic->carry, (size_t)pyramidic->carry_len);
            want_bytes -= pyramidic->carry_len;
        }
        r = audio_element_input(self, (char *)ptr + pyramidic->carry_len,
                                want_bytes);
        pyramidic->feed_calls++;
        if (r > 0) {
            int total = pyramidic->carry_len + r;
            int frames = total / frame_bytes;
            int rem = total % frame_bytes;
            if (frames > 0) {
                if (!pyramidicInputPagesCommit(st, frames)) {
                    ESP_LOGE(TAG, "feed commit failed: frames=%d backlog=%d "
                                  "cap=%d room=%d",
                             frames, pyramidicInputBacklog(st),
                             st->inputBufferSize, room);
                    break;
                }
                pyramidicUpdateNumInputSamples(st, frames);
                fed_frames += frames;
                pyramidic->fed_total += (uint32_t)(frames * frame_bytes);
                if (fed_frames > pyramidic->feed_max_burst) {
                    pyramidic->feed_max_burst = fed_frames;
                }
            }
            pyramidic->carry_len = rem;  // park a sub-frame tail for the next read
            if (rem > 0) {
                memcpy(pyramidic->carry, (char *)ptr + frames * frame_bytes,
                       (size_t)rem);
            }
            if (r < want_bytes) {
                break;   // partial read: ring dry or read-wait timeout
            }
        } else if (r == AEL_IO_DONE) {
            pyramidic->feed_eof = 1;  // decoder ring done; flush starts after the drain
            break;
        } else if (r == AEL_IO_TIMEOUT || r == 0) {
            break;       // no data now; the drain proceeds
        } else {
            return r;
        }
    }
    pyramidic->feed_bytes += (uint32_t)(fed_frames * frame_bytes);
    if (fed_frames == 0) pyramidic->feed_dry++;  // dry-burst counter for the close-time line
    return fed_frames;
}

/* Rationale: drain the core output pages directly to the sink. The core page
ring is the output buffer: no element scratch, no extra copy. Only whole
accepted frames are consumed; a partial acceptance keeps the remainder for
the next drain and flags the sink refusal. */
static IRAM_ATTR int sink_drain_pages(audio_element_handle_t self, pyramidic_t *pyramidic,
                            int max_frames, bool *refused, bool *partial)
{
    pyramidicStream st = pyramidic->stream;
    int ch = st->numChannels;
    int frame_bytes = (int)sizeof(short) * ch;
    int pushed_frames = 0;
    if (refused != NULL) *refused = false;
    if (partial != NULL) *partial = false;

    while (max_frames > 0 && st->numOutputSamples > 0) {
        struct pyramidicOutputPage *p = st->outputPageHead;
        if (p == NULL) {
            break;
        }
        int avail = p->fill - p->readOff;  // frames left in the head page
        if (avail <= 0) {
            /* Empty page (possible after a truncate boundary): drop it. */
            pyramidicOutputPageUnlinkHead(st, p);
            continue;
        }
        int n = (avail > max_frames) ? max_frames : avail;  // clamp to the caller's frame budget
        int bytes = n * frame_bytes;
        int pushed = audio_element_output(self,
                                          (char *)(p->data + p->readOff * ch),
                                          bytes);
        if (pushed <= 0) {
            if (pushed < 0 && pushed != AEL_IO_DONE) {
                return pushed;
            }
            if (refused != NULL) *refused = true;
            break;
        }
        int accepted = pushed / frame_bytes;  // whole frames only
        if (accepted <= 0) {
            if (refused != NULL) *refused = true;
            break;
        }
        /* Sink took tail bytes; re-sent next drain (drifts alignment). */
        if (pushed % frame_bytes != 0 && partial != NULL) {
            *partial = true;
        }
        p->readOff += accepted;
        st->numOutputSamples -= accepted;
        max_frames -= accepted;
        pushed_frames += accepted;
        if (p->readOff >= p->fill) {
            pyramidicOutputPageUnlinkHead(st, p);
        }
        if (accepted < n) {
            /* Sink datapath is full; the rest of this page stays queued. */
            if (refused != NULL) *refused = true;
            break;
        }
    }
    return pushed_frames * frame_bytes;
}

#if PYRAMIDIC_ELEMENT_FEED_MODE != 1
/* Rationale: the simple tick's drain cycle. Feed the core input from the
decoder ring whenever there is free space (capacity is frozen at create); when
the core holds one window, process; drain the core output pages directly to
the sink; repeat until the backlog is below one window, the sink refuses, or a
pass makes no progress. */
static int element_drain_cycle(audio_element_handle_t self, pyramidic_t *pyramidic,
                               int max_frames, bool *sink_refused,
                               int *fed_frames_out)
{
    pyramidicStream st = pyramidic->stream;
    int frame_bytes = (int)sizeof(short) * st->numChannels;
    int pushed_bytes = 0;
    int pushed_frames = 0;
    int fed_total = 0;
    int target = st->inputBufferSize;  // logical capacity: the feed high-water
    if (sink_refused != NULL) *sink_refused = false;

    for (;;) {
        int backlog = pyramidicInputBacklog(st);
        int fed = 0;
        if (backlog < target && !pyramidic->feed_eof) {
            fed = direct_feed(self, pyramidic, target);
            if (fed < 0) {
                return fed;
            }
            fed_total += fed;
        }

        backlog = pyramidicInputBacklog(st);
        int processed = 0;
        /* Rationale: drain-first backpressure. The output page ring grows
        freely, so processing while the sink is behind would decode the whole
        asset into heap. The one-window output budget is the high-water: only
        process when the ring holds less than that (the drain below then
        empties it). */
        if (backlog >= st->maxRequired &&
            pyramidicSamplesAvailable(st) < st->outputBudget) {
            if (pyramidicProcessStream(st)) {
                processed = 1;
            } else {
                pyramidic_log_process_fail(pyramidic);
            }
        }

        bool refused = false;
        bool partial = false;
        /* -1 = caller has no limit; the sink needs a positive bound. */
        int max_now = (max_frames < 0) ? 0x7fffffff
                                       : max_frames - pushed_frames;
        int pushed = (max_now > 0)
            ? sink_drain_pages(self, pyramidic, max_now, &refused, &partial)
            : 0;
        if (pushed < 0) {
            return pushed;
        }
        if (partial) {
            ESP_LOGW(TAG, "sink accepted a partial frame; output alignment "
                          "may drift");
        }
        pushed_bytes += pushed;
        pushed_frames += pushed / frame_bytes;

        if (refused) {
            if (sink_refused != NULL) *sink_refused = true;
            break;
        }
        if (pyramidicInputBacklog(st) < st->maxRequired) {
            break;  // below one window: wait for the next tick
        }
        if (fed == 0 && processed == 0 && pushed == 0) {
            break;   // no progress; never spin
        }
    }
    if (fed_frames_out != NULL) *fed_frames_out = fed_total;
    return pushed_bytes;
}
#else
/* Rationale: atomic tick. Same fill burst as the simple loop, then at most one
process and one drain; the next tick re-feeds. Trades the loop's steady top-up
for one regular unit of work per tick, giving the decoder ring a periodic pull
pattern. */
static int element_atomic_cycle(audio_element_handle_t self, pyramidic_t *pyramidic,
                                int *fed_frames_out)
{
    pyramidicStream st = pyramidic->stream;
    int fed_total = 0;
    bool refused = false;
    bool partial = false;

    if (pyramidicInputBacklog(st) < st->inputBufferSize && !pyramidic->feed_eof) {
        int fed = direct_feed(self, pyramidic, st->inputBufferSize);
        if (fed < 0) {
            return fed;
        }
        fed_total = fed;
    }

    /* Rationale: one process per tick, same W gate and one-W output budget as
    the simple loop; a sub-W backlog waits for the next fill. */
    if (pyramidicInputBacklog(st) >= st->maxRequired &&
        pyramidicSamplesAvailable(st) < st->outputBudget) {
        if (!pyramidicProcessStream(st)) {
            pyramidic_log_process_fail(pyramidic);
        }
    }

    /* Rationale: sink_drain_pages gates on max_frames > 0, so the atomic
    single-shot drain must pass a positive bound (the simple loop converts its
    -1 "no limit" through max_now before calling). Passing -1 here drained
    nothing and the run starved. */
    int pushed = sink_drain_pages(self, pyramidic, 0x7fffffff, &refused, &partial);
    if (pushed < 0) {
        return pushed;
    }
    if (partial) {
        ESP_LOGW(TAG, "sink accepted a partial frame; output alignment "
                      "may drift");
    }
    if (fed_frames_out != NULL) *fed_frames_out = fed_total;
    return pushed;
}
#endif

#define PYRAMIDIC_FLUSH_BLOCK_FRAMES 128  // 512-byte stack block: 128 frames x 2 ch x 16-bit

/* Safety guard (not a measured threshold): max consecutive refused zero-byte
sink drains during EOF flush before ending the flush cleanly so a permanently
stalled sink cannot wedge the task or grow output pages unboundedly. */
#ifndef PYRAMIDIC_FLUSH_STALL_LIMIT
#define PYRAMIDIC_FLUSH_STALL_LIMIT 50  // ~500 ms at 100 Hz FreeRTOS tick rate
#endif

/* Rationale: the element-fed EOF flush. A small stack zero block feeds the
core's free space; the output pages drain as usual and the existing flush
accounting (expected count, truncation, residue reset) closes the run.
Cold-placed: runs once at EOF, never on the steady-state hot path. */
static PYRAMIDIC_COLD_SECTION int element_flush(audio_element_handle_t self, pyramidic_t *pyramidic)
{
    pyramidicStream st = pyramidic->stream;
    int frame_bytes = (int)sizeof(short) * st->numChannels;
    /* Frames the finished stream owes at the current speed; 2W covers the
    queued real tail plus the pitch/overlap history. */
    int expected = pyramidicFlushExpectedSamples(st);
    int need_zeros = 2 * st->maxRequired;
    int zeros_fed = 0;
    int pushed_frames = 0;
    int guard = 0;
    int stall_ticks = 0;
    bool last_refused = false;
    short zero_block[PYRAMIDIC_FLUSH_BLOCK_FRAMES * 2];

    memset(zero_block, 0, sizeof(zero_block));

    /* 512 x 128 = 65,536 frames (~2.1x 241 min feed steps for 2W = 30,780 at
    500 kHz; process-only passes also count). Drain-first backpressure gates
    production so output never grows past expected or past outputBudget while
    the sink refuses; stall_ticks bounds consecutive zero-byte refusals. */
    for (;;) {
        int max_now = expected - pushed_frames;
        if (max_now <= 0) {
            break;
        }
        int queued = pyramidicSamplesAvailable(st);
        bool can_produce = (zeros_fed < need_zeros) &&
                           (guard < 512) &&
                           (queued < max_now) &&
                           !(last_refused && st->outputBudget > 0 &&
                             queued >= st->outputBudget);
        if (can_produce) {
            guard++;
            int backlog = pyramidicInputBacklog(st);
            int free_f = st->maxRequired - backlog;
            if (free_f > 0) {
                int n = free_f;
                int remain = need_zeros - zeros_fed;
                if (n > remain) n = remain;
                if (n > PYRAMIDIC_FLUSH_BLOCK_FRAMES) {
                    n = PYRAMIDIC_FLUSH_BLOCK_FRAMES;
                }
                if (!pyramidicFeedShortToStream(st, zero_block, n)) {
                    break;
                }
                zeros_fed += n;
            }
            if (!pyramidicProcessStream(st)) {
                pyramidic_log_process_fail(pyramidic);
                break;
            }
        } else if (queued <= 0) {
            /* Nothing left queued to drain and production is done or capped. */
            break;
        }

        max_now = expected - pushed_frames;
        if (max_now <= 0) {
            break;
        }
        bool refused = false;
        bool partial = false;
        int pushed = sink_drain_pages(self, pyramidic, max_now, &refused,
                                      &partial);
        if (pushed < 0) {
            return pushed;
        }
        if (partial) {
            ESP_LOGW(TAG, "flush sink accepted a partial frame");
        }
        pushed_frames += pushed / frame_bytes;
        last_refused = refused;

        if (refused && pushed == 0) {
            stall_ticks++;
            if (stall_ticks >= PYRAMIDIC_FLUSH_STALL_LIMIT) {
                ESP_LOGW(TAG, "flush sink stalled for %d ticks; dropping %d "
                              "remaining frames",
                         stall_ticks, expected - pushed_frames);
                break;
            }
            /* Yield so a downstream sink task on the shared core can drain. */
            vTaskDelay(1);
        } else if (pushed > 0) {
            stall_ticks = 0;
        } else if (!can_produce && zeros_fed >= need_zeros) {
            break;
        }
    }
    {
        int tail = expected - pushed_frames;
        if (tail < 0) tail = 0;
        pyramidicCompactFlushFinish(st, tail);  // truncate to the tail and reset the flush residues
    }
    return pushed_frames * frame_bytes;
}

/* Rationale: ADF open callback: create the stream, apply the runtime policy,
and arm the direct-feed timeout, so the task starts from a known state. */
static esp_err_t _pyramidic_open(audio_element_handle_t self)
{
    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);

    /* Rationale: reject out-of-contract formats before the core silently clamps
    them; the same range init and set_info enforce. */
    if (!pyramidic_valid_rate(pyramidic->config.sample_rate) ||
        !pyramidic_valid_channels(pyramidic->config.channels)) {
        ESP_LOGE(TAG, "invalid rate/channel: %d/%d",
                 pyramidic->config.sample_rate, pyramidic->config.channels);
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Opening Pyramidic: %dHz, %dch",
             pyramidic->config.sample_rate, pyramidic->config.channels);

    pyramidic->stream = pyramidicCreateStream(pyramidic->config.sample_rate,
                                      pyramidic->config.channels);
    if (pyramidic->stream == NULL) {
        ESP_LOGE(TAG, "Failed to create Pyramidic stream");
        return ESP_FAIL;
    }

    pyramidic_configure_stream(pyramidic);
    ESP_LOGI(TAG, "Core scheduling: %s (rate=%dHz ch=%d)",
             pyramidic->stream->compactMode ? "compact" : "non-compact",
             pyramidic->stream->sampleRate, pyramidic->stream->numChannels);
    /* 0 = non-blocking. */
    audio_element_set_input_timeout(self,
                                    pdMS_TO_TICKS(PYRAMIDIC_ELEMENT_FEED_WAIT_MS));
    pyramidic->process_count = 0;  // heartbeat cadence starts here

    ESP_LOGI(TAG, "Direct feed: mode=%s wait=%d ms ring=%d B",
             PYRAMIDIC_ELEMENT_FEED_MODE ? "atomic" : "simple",
             (int)PYRAMIDIC_ELEMENT_FEED_WAIT_MS, pyramidic->config.feed_ring_bytes);
    /* Rationale: one human-readable input-geometry line at open; the
    machine-readable PYRAMIDIC_INPUT_GEOM line is printed once at close. */
    {
        pyramidic_stream_sizes_t geom = {0};
        pyramidic_fill_sizes(pyramidic, &geom);
        ESP_LOGI(TAG, "Core input pages: %d B x %d cap (+1 spare), cfg %d, "
                      "capacity %d B",
                 geom.input_page_bytes, geom.input_pages_cap,
                 geom.input_pages_cfg, geom.input_bytes);
    }
    return ESP_OK;
}

/* Rationale: ADF close callback: audit the live path, cache the final geometry
for the calling app, log the feed truth, then destroy the stream. */
static esp_err_t _pyramidic_close(audio_element_handle_t self)
{
    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);

    /* Rationale: close-time audit — which search actually ran, read from the
    live stream (grid + rate), not from the request. */
    if (pyramidic->stream) {
        ESP_LOGI(TAG, "Pyramidic path: %s gs=%d (rate=%dHz)",
                 pyramidic_band_label(pyramidic->stream->sampleRate),
                 pyramidic->stream->gridSnapSkip, pyramidic->stream->sampleRate);
    }
    ESP_LOGI(TAG, "Pyramidic closed");

    /* Rationale: cache the final geometry before the stream dies. The calling
    app prints its close-time report line after the run, and the element closes
    at EOF first; without this cache the page high-water is lost. */
    if (pyramidic->stream) {
        pyramidic_fill_sizes(pyramidic, &pyramidic->last_sizes);
        pyramidic->have_last_sizes = true;
        /* Rationale: machine-readable page geometry at close. cap_bytes is the
        frozen logical capacity (the element's feed limit); alloc includes the
        one spare page. */
        ESP_LOGI(TAG, "PYRAMIDIC_INPUT_GEOM page_bytes=%d page_frames=%d cfg=%d "
                      "cap=%d alloc=%d high=%d cap_bytes=%d",
                 pyramidic->last_sizes.input_page_bytes,
                 pyramidic->last_sizes.input_page_frames,
                 pyramidic->last_sizes.input_pages_cfg,
                 pyramidic->last_sizes.input_pages_cap,
                 pyramidic->last_sizes.input_pages_alloc,
                 pyramidic->last_sizes.input_pages_high,
                 pyramidic->last_sizes.input_bytes);
        /* Rationale: direct-feed truth at close. mode is the compile-time tick
        shape, calls audio_element_input calls, bytes the frames committed to
        the core, dry the zero-commit bursts, max_burst the largest frames per
        burst, carry the leftover bytes at EOF (non-zero only after a
        frame-alignment defect). */
        ESP_LOGI(TAG, "PYRAMIDIC_FEED mode=%d calls=%u bytes=%u dry=%u "
                      "max_burst=%d carry=%d",
                 (int)PYRAMIDIC_ELEMENT_FEED_MODE,
                 (unsigned)pyramidic->feed_calls, (unsigned)pyramidic->feed_bytes,
                 (unsigned)pyramidic->feed_dry, pyramidic->feed_max_burst,
                 pyramidic->carry_len);
        pyramidicDestroyStream(pyramidic->stream);  // frees the stream and its page pools
        pyramidic->stream = NULL;
    }
    return ESP_OK;
}

/* Cold diagnostic helpers (rare EOF carry, wedge check, and 1/256 heartbeat
logging) split out of IRAM _pyramidic_process() so healthy steady-state ticks
avoid ESP_LOG* / esp_log_timestamp() code & literals. */
static PYRAMIDIC_COLD_SECTION void pyramidic_log_eof_carry(pyramidic_t *pyramidic)
{
    ESP_LOGW(TAG, "EOF with %d-byte frame carry dropped (alignment "
                  "defect)", pyramidic->carry_len);
    pyramidic->carry_len = 0;
}

static PYRAMIDIC_COLD_SECTION bool pyramidic_check_wedge_and_log(pyramidic_t *pyramidic)
{
    uint32_t now = esp_log_timestamp();
    int last_code = (pyramidic->stream != NULL)
        ? pyramidic->stream->lastFailCode
        : PYRAMIDIC_FAIL_NULL_BUFS;
    bool alloc_fail = (last_code == PYRAMIDIC_FAIL_PRESIZE_OUT ||
                       last_code == PYRAMIDIC_FAIL_GROW_OUT ||
                       last_code == PYRAMIDIC_FAIL_GROW_IN);
    uint32_t trip = alloc_fail
        ? (uint32_t)PYRAMIDIC_ELEMENT_FAIL_ALLOC_TRIP_MS
        : (uint32_t)PYRAMIDIC_ELEMENT_FAIL_UNARMED_TRIP_MS;
    if (now - pyramidic->fail_streak_ms > trip) {
        ESP_LOGE(TAG,
                 "process wedged: %u fails, 0 drained for %ums "
                 "(last stage=%s backlog=%d) — ending run",
                 (unsigned)pyramidic->fail_streak,
                 (unsigned)(now - pyramidic->fail_streak_ms),
                 pyramidic_fail_label(last_code),
                 (pyramidic->stream != NULL)
                     ? pyramidicInputBacklog(pyramidic->stream) : -1);
        return true;
    }
    return false;
}

static PYRAMIDIC_COLD_SECTION void pyramidic_log_heartbeat(const pyramidic_t *pyramidic)
{
    ESP_LOGI(TAG, "Pyramidic running: speed=%.2f pitch=1.0 | path=%s gs=%d",
             pyramidicGetSpeed(pyramidic->stream),
             pyramidic_band_label(pyramidic->stream->sampleRate),
             pyramidic->stream->gridSnapSkip);
}

/* Rationale: time-stretching requires a feed/process/drain step. Simple mode
runs the full loop (feed to capacity, process while a window is held, drain to
the sink, repeat until below one window); atomic mode runs one fill burst, at
most one process, and one drain per tick. */
static IRAM_ATTR int _pyramidic_process(audio_element_handle_t self, char *in_buffer,
                          int in_len)
{
    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);
    (void)in_buffer;
    (void)in_len;

    if (pyramidic->stream == NULL) {
        return AEL_IO_FAIL;
    }
    if (pyramidic->flush_done) {
        return AEL_IO_DONE;  // the flush already closed the stream
    }

    int frame_bytes = (int)sizeof(short) * pyramidic->stream->numChannels;
    int fed_frames = 0;
    int pushed;
#if PYRAMIDIC_ELEMENT_FEED_MODE == 1
    /* Rationale: FEED_MODE is a compile-time tick shape, so the branch
    vanishes instead of costing a runtime test per tick. */
    pushed = element_atomic_cycle(self, pyramidic, &fed_frames);
#else
    {
        bool refused = false;
        pushed = element_drain_cycle(self, pyramidic, -1, &refused, &fed_frames);
    }
#endif
    if (pushed < 0) {
        return pushed;
    }

    /* Rationale: a trailing sub-frame carry at EOF cannot be played; drop it
    loudly once so an alignment defect is visible in the log. */
    if (__builtin_expect(pyramidic->feed_eof && pyramidic->carry_len > 0, 0)) {
        pyramidic_log_eof_carry(pyramidic);
    }

    /* Rationale: EOF with less than one window left: the normal tick cannot
    process, so the flush feeds zeros, drains the tail, and ends the stream. */
    if (__builtin_expect(pyramidic->feed_eof &&
        pyramidicInputBacklog(pyramidic->stream) < pyramidic->stream->maxRequired, 0)) {
        int flushed = element_flush(self, pyramidic);
        if (flushed < 0) {
            return flushed;
        }
        pyramidic->flush_done = 1;  // one flush per open
        return AEL_IO_DONE;
    }

    if (!pyramidic->fail_last) {
        pyramidic->fail_streak = 0;
    }
    pyramidic->fail_last = false;

    /* Rationale: wedge guard (safety). Only invokes esp_log_timestamp() when a
    failure streak is active after input arrived, never on healthy ticks. */
    if (__builtin_expect(pyramidic->fed_total > 0 && pyramidic->fail_streak > 0, 0)) {
        if (pyramidic_check_wedge_and_log(pyramidic)) {
            return AEL_IO_FAIL;
        }
    }

    /* Rationale: a short line every 256 process calls so a board owner
    watching the run sees the DSP is alive. Gated on a clean failure streak. */
    if (__builtin_expect((++pyramidic->process_count & 255u) == 0 &&
                         pyramidic->fail_streak == 0, 0)) {
        pyramidic_log_heartbeat(pyramidic);
    }

    if (pushed > 0) {
        return pushed;
    }
    if (fed_frames > 0) {
        return fed_frames * frame_bytes;
    }
    /* Rationale: no data arrived this tick (feed dry and nothing drained).
    Sleep for at least one FreeRTOS tick so the decoder/source tasks can run on
    the shared core — pdMS_TO_TICKS(2) is 0 ticks at CONFIG_FREERTOS_HZ=100 and
    would only yield, producing a hot spin that tripped the task WDT and timed
    out source teardown. The next tick's feed is the first action again. */
    vTaskDelay(1);
    return 1;
}

/* Rationale: ADF destroy callback: release the element state; a stream left
open is destroyed first (close is the normal free path). */
static esp_err_t _pyramidic_destroy(audio_element_handle_t self)
{
    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);
    /* Rationale: close normally frees the buffers; this is the defensive path
    for a destroy without close. */
    if (pyramidic->stream != NULL) {
        pyramidicDestroyStream(pyramidic->stream);
        pyramidic->stream = NULL;
    }
    free(pyramidic);
    return ESP_OK;
}

/* Rationale: fill the geometry from the live stream (stream must be open).
Shared by the public getter and the close-time cache so both report the same
fields. */
static void pyramidic_fill_sizes(const pyramidic_t *pyramidic, pyramidic_stream_sizes_t *out)
{
    pyramidicStream st = pyramidic->stream;
    int frame_bytes = (int)sizeof(short) * st->numChannels;
    out->max_required_frames = st->maxRequired;
    /* Logical capacity: the element's feed limit. */
    out->input_bytes = st->inputBufferSize * frame_bytes;
    out->input_page_frames = st->inputPageFrames;
    out->input_page_bytes = st->inputPageFrames * frame_bytes;
    out->input_pages_cfg = PYRAMIDIC_INPUT_RESERVE_PAGES;
    out->input_pages_cap = (st->inputPageFrames > 0)
                               ? st->inputBufferSize / st->inputPageFrames
                               : 0;
    out->input_pages_alloc = st->inputPageAlloc;
    out->input_pages_high = st->inputPageHigh;
    out->output_bytes = st->outputBufferSize * frame_bytes;
    out->skip3_bytes = st->skip3BufSize * (int)sizeof(short);
    /* Pitch-search scratch, shorts -> bytes. */
    out->skipn_bytes = st->skipNBufSize * (int)sizeof(short);
    out->budget_frames = st->outputBudget;  // one-window output budget (W)
    out->grid_snap = st->gridSnapSkip;
    out->output_page_frames = st->outputPageFrames;
    out->output_page_bytes = st->outputPageFrames * frame_bytes;
    out->output_start_pages = PYRAMIDIC_OUT_START_PAGES;
    out->output_max_pages = 0;  // Rationale: no page cap; output pages grow freely
    out->output_pages_high = st->outputPageHigh;
    out->output_pages_alloc = st->outputPageAlloc;
    out->feed_wait_ms = PYRAMIDIC_ELEMENT_FEED_WAIT_MS;
    out->feed_mode = PYRAMIDIC_ELEMENT_FEED_MODE;
    out->feed_calls = (int)pyramidic->feed_calls;
    out->feed_bytes = (int)pyramidic->feed_bytes;
    out->feed_dry = (int)pyramidic->feed_dry;
    out->feed_max_burst = pyramidic->feed_max_burst;
}

/* Rationale: live core geometry for the caller's close-time machine line.
NULL-safe by design: the calling app calls it for Pyramidic legs only. While
the stream is open the values are live; after close the last live snapshot is
returned so the run's page high-water survives the EOF close. */
esp_err_t pyramidic_element_stream_sizes(audio_element_handle_t self,
                                     pyramidic_stream_sizes_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));  // zeros on every error and no-stream return
    if (self == NULL) {
        return ESP_OK;  // an unopened element reports zeros
    }
    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);
    if (pyramidic == NULL) {
        return ESP_OK;
    }
    if (pyramidic->stream != NULL) {
        pyramidic_fill_sizes(pyramidic, out);
    } else if (pyramidic->have_last_sizes) {
        *out = pyramidic->last_sizes;
    }
    return ESP_OK;
}

/* Rationale: construct the element: copy the caller config, clamp pitch to the
v1 time-stretch contract, fill task defaults, and wire the ADF callbacks. */
audio_element_handle_t pyramidic_element_init(pyramidic_element_cfg_t *config)
{
    if (config == NULL) {
        return NULL;
    }

    pyramidic_t *pyramidic = (pyramidic_t *)calloc(1, sizeof(pyramidic_t));
    if (pyramidic == NULL) {
        return NULL;
    }
    memcpy(&pyramidic->config, config, sizeof(pyramidic_element_cfg_t));

    /* Rationale: reject out-of-contract formats at construction; the core would
    otherwise clamp them silently. Same range open and set_info enforce. */
    if (!pyramidic_valid_rate(pyramidic->config.sample_rate) ||
        !pyramidic_valid_channels(pyramidic->config.channels)) {
        ESP_LOGE(TAG, "invalid rate/channel: %d/%d",
                 pyramidic->config.sample_rate, pyramidic->config.channels);
        free(pyramidic);
        return NULL;
    }

    /* Rationale: v1 is time-stretching only; keep the config honest even if a
    caller passes a non-unity pitch. */
    if (pyramidic->config.pitch != 1.0f) {
        ESP_LOGW(TAG, "pitch %.2f clamped to 1.0 (time-stretching only)",
                 pyramidic->config.pitch);
        pyramidic->config.pitch = 1.0f;
    }

    /* 0 = use the element default (4 KB). */
    if (pyramidic->config.task_stack <= 0) {
        pyramidic->config.task_stack = PYRAMIDIC_ELEMENT_TASK_STACK;
    }

    audio_element_cfg_t el_cfg = DEFAULT_AUDIO_ELEMENT_CONFIG();
    el_cfg.open = _pyramidic_open;
    el_cfg.close = _pyramidic_close;
    el_cfg.process = _pyramidic_process;
    el_cfg.destroy = _pyramidic_destroy;
    el_cfg.task_core = pyramidic->config.task_core;
    el_cfg.task_prio = pyramidic->config.task_prio;
    el_cfg.task_stack = pyramidic->config.task_stack;
    el_cfg.out_rb_size = pyramidic->config.out_rb_size;
    el_cfg.stack_in_ext = pyramidic->config.stack_in_ext;
    /* Rationale: the element owns no input buffer; the decoder ring read is
    direct, so the task passes (NULL, 0) to process. */
    el_cfg.buffer_len = 0;
    el_cfg.tag = TAG;

    audio_element_handle_t el = audio_element_init(&el_cfg);
    if (el) {
        audio_element_setdata(el, pyramidic);
        audio_element_set_input_timeout(el,
                                        pdMS_TO_TICKS(PYRAMIDIC_ELEMENT_FEED_WAIT_MS));
    } else {
        free(pyramidic);  // init failed: drop the element state
    }
    return el;
}

/* Rationale: decoder-driven ADF pipelines report their format after element
creation, so the element accepts it before open and recreates the engine on a
live change. */
esp_err_t pyramidic_element_set_info(audio_element_handle_t self, int rate, int ch)
{
    if (self == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);
    if (pyramidic == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (pyramidic->config.sample_rate == rate && pyramidic->config.channels == ch) {
        return ESP_OK;
    }
    if (!pyramidic_valid_rate(rate) || !pyramidic_valid_channels(ch)) {
        ESP_LOGE(TAG, "invalid rate/channel: %d/%d", rate, ch);
        return ESP_ERR_INVALID_ARG;
    }

    /* Rationale: a rate/channel change recreates the engine inside the element,
    which drops in-flight audio — announce it once so callers that care start a
    fresh stream. Speed/pitch changes never reach this path. */
    if (pyramidic->stream != NULL) {
        ESP_LOGW(TAG, "rate/channel change %d/%d -> %d/%d: recreating engine; "
                      "in-flight audio is dropped",
                 pyramidic->config.sample_rate, pyramidic->config.channels, rate, ch);
        pyramidicDestroyStream(pyramidic->stream);  // drop in-flight audio with the old engine
        pyramidic->stream = NULL;
        pyramidic->config.sample_rate = rate;
        pyramidic->config.channels = ch;
        pyramidic->stream = pyramidicCreateStream(rate, ch);
        if (pyramidic->stream == NULL) {
            ESP_LOGE(TAG, "Failed to recreate Pyramidic stream at %dHz/%dch",
                     rate, ch);
            return ESP_ERR_NO_MEM;
        }
        pyramidic_configure_stream(pyramidic);  // same policy as open
    } else {
        pyramidic->config.sample_rate = rate;
        pyramidic->config.channels = ch;  // not open yet: just record the format
    }

    return ESP_OK;
}

/* Rationale: apply the live speed knob and enforce the v1 time-stretch
contract: pitch is clamped to unity, a non-positive argument leaves that value
unchanged, and speed is bounded by PYRAMIDIC_MAX_SPEED. */
esp_err_t pyramidic_element_set_pitch_and_speed_info(audio_element_handle_t self,
                                                 float pitch, float speed)
{
    if (self == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    pyramidic_t *pyramidic = (pyramidic_t *)audio_element_getdata(self);
    if (pyramidic == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (pitch <= 0.0f && speed <= 0.0f) {  // non-positive means "leave unchanged"
        return ESP_OK;
    }

    if (pitch > 0.0f) {
        /* Accepted-range guard: every accepted pitch is still clamped to
        unity in 1.0.0. */
        if (pitch < PYRAMIDIC_ELEMENT_MIN_PITCH ||
            pitch > PYRAMIDIC_ELEMENT_MAX_PITCH) {
            ESP_LOGE(TAG, "pitch must be in [%.1f, %.1f], got %.2f",
                     PYRAMIDIC_ELEMENT_MIN_PITCH, PYRAMIDIC_ELEMENT_MAX_PITCH,
                     pitch);
            return ESP_ERR_INVALID_ARG;
        }
        if (pitch != 1.0f) {
            ESP_LOGW(TAG, "pitch %.2f clamped to 1.0 (time-stretching only)",
                     pitch);
        }
        pyramidic->config.pitch = 1.0f;
    }

    if (speed > 0.0f) {
        /* Rationale: the element contract is [get_min_speed(),
        get_max_speed()]. The floor is the unified 0.1x; the ceiling is the
        core cap queried from the core getter (64x), so this guard and the
        caller's search policy agree without restating the number. The upstream
        reference 20x (PYRAMIDIC_UPSTREAM_MAX_SPEED) is not the release cap. */
        float min_speed = pyramidic_element_get_min_speed();
        float max_speed = pyramidic_element_get_max_speed();
        if (speed < min_speed || speed > max_speed) {
            ESP_LOGE(TAG, "speed must be in [%.1f, %.1f], got %.2f",
                     min_speed, max_speed, speed);
            return ESP_ERR_INVALID_ARG;
        }
        pyramidic->config.speed = speed;
    }

    if (pyramidic->stream != NULL) {
        pyramidicSetPitch(pyramidic->stream, 1.0f);
        /* Live: apply now, else next open. */
        pyramidicSetSpeed(pyramidic->stream, pyramidic->config.speed);
    }

    return ESP_OK;
}

/* Rationale: element speed contract getters. The floor is the unified core
floor PYRAMIDIC_MIN_SPEED (0.1x), shared with the core and PC so the surfaces
cannot drift. The ceiling is the core cap, asked from pyramidicGetMaxSpeed(),
so the element never restates 64x and a future cap change has one home.
Read-only; the setter guard enforces the pair. */
float pyramidic_element_get_min_speed(void)
{
    return PYRAMIDIC_ELEMENT_MIN_SPEED;
}

float pyramidic_element_get_max_speed(void)
{
    return pyramidicGetMaxSpeed();
}

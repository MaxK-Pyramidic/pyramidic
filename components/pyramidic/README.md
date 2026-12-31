# Pyramidic component

An ESP-ADF audio element that changes playback speed without changing pitch.
It wraps the `Pyramidic` DSP core: a flat engine derived from Bill Cox's
upstream Sonic library (see NOTICE), with the C optimizations and Hanning LUT
in one flat source set. Version 1.0.0. Licensed under Apache-2.0; see the
repository `LICENSE` and `NOTICE`.

## API

The standalone public C header `pyramidic.h` is the C API surface (including
the read-only `pyramidicInputCapacity()` getter, the logical input queue
capacity in frames, for bounding feed calls). The element is the ADF surface.

| Symbol | Purpose |
|---|---|
| `DEFAULT_PYRAMIDIC_ELEMENT_CONFIG()` | Initializer for `pyramidic_element_cfg_t` with the supported defaults. |
| `pyramidic_element_init(pyramidic_element_cfg_t *config)` | Create the element handle. Returns `NULL` on allocation failure. |
| `pyramidic_element_set_info(el, rate, ch)` | Set sample rate and channel count before open. Rate/channel changes on an already-open stream recreate the engine and drop in-flight audio — stop or pause the pipeline first (not safe to call concurrently with element processing). |
| `pyramidic_element_set_pitch_and_speed_info(el, pitch, speed)` | Set pitch and speed. A non-positive argument leaves that value unchanged. Pitch is clamped to 1.0 in 1.0.0. The accepted speed range is the element contract below. |
| `pyramidic_element_get_min_speed()` / `pyramidic_element_get_max_speed()` | Read-only element speed contract: floor 0.1x; ceiling is the core cap, queried from the core getter (`pyramidicGetMaxSpeed()`, 64x). |

Config fields mirror the stock `audio_sonic` element so an existing pipeline
can switch with a field mapping. `skip_factor`, `step_factor`, and
`resample_linear_interpolate` are accepted but ignored in v1 (resampler stub;
no chord pitch).

## Integration

Add the component to your project and require it from your main component
(the component requires `audio_pipeline`):

```cmake
idf_component_register(SRCS "main.c"
                       REQUIRES pyramidic audio_pipeline)
```

```c
#include "pyramidic_element.h"

pyramidic_element_cfg_t cfg = DEFAULT_PYRAMIDIC_ELEMENT_CONFIG();
cfg.sample_rate = 48000;
cfg.channels = 2;

audio_element_handle_t pyramidic = pyramidic_element_init(&cfg);
audio_pipeline_register(pipeline, pyramidic, "pyramidic");
```

Set the real format after the decoder reports it, before the pipeline is opened:

```c
pyramidic_element_set_info(pyramidic, decoder_rate, decoder_channels);
pyramidic_element_set_pitch_and_speed_info(pyramidic, 1.0f, speed);
```

## Buffering policy

By default the element ships the paged direct-feed shape: the core input is a
page ring, read straight from the decoder ring into free page space.

| Knob | Shipped default (owner) | Meaning |
|---|---|---|
| `PYRAMIDIC_INPUT_PAGE_BYTES` | 2048 (core) | One core input page in bytes (rounded down to whole frames). |
| `PYRAMIDIC_INPUT_RESERVE_PAGES` | 3 (core; example menuconfig default 3, ESP32-S2 1) | Capacity is frozen at open: `ceil(W / page frames) + reserve`. Menuconfig-selectable 0–8; each page is a fixed 2,048 bytes. |
| `PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS` | 0 (core) | Output page size in half-windows. 0 = auto (same as N=1); N >= 1 requests the grid-rounded `ceil(N * W / 2)` frames, clamped up to the largest single emit. N=2 equals one full window W. |
| `PYRAMIDIC_OUT_START_PAGES` | 1 (core) | Output pages pre-allocated at stream open; the ring grows freely afterwards. |
| `PYRAMIDIC_ELEMENT_FEED_MODE` | 1 (element) | 1 = atomic (one process + one drain per tick); 0 = simple drain loop. |
| `PYRAMIDIC_ELEMENT_FEED_WAIT_MS` | 10 (element) | ADF input-read timeout for the direct feed; 0 never waits. |

The core and element defaults are the one shipped shape (2,048 B / 3, ESP32-S2 example 1 / auto /
start 1 / atomic / 10 ms), pinned by the micro-app build recipe and forwarded
to both app and component so the boot fingerprint cannot disagree with the
build; there is no third defaults source.

### Pitch-search geometry

The shipped build uses one fixed configuration set in the build recipe
(calibrated via multi-source audio listening tests; no form selector or
menuconfig choice for internal search forms); the boot fingerprint prints
`form=unified-pyramid`. `pyramidic_cold.ld` orders Xtensa cold literals before cold code.

| Range | Geometry |
|---|---|
| >=22.05 kHz (to 500 kHz) | unified PYRAMID: coarse skip `C = 3*floor(F/(3*3675))` frames (= `3*floor(F/11025)`; 11025 = 3*3675, so C is a multiple of 3) |
| <22.05 kHz | low-rate ladder (FINE_ONLY/PYR2/PYR3/PYR4) |
| all search/fine | one fixed search/fine kernel |

The public `pyramidicWriteShortToStream()` path works on the paged core: the
core loops `pyramidicFeedShortToStream()` + `pyramidicProcessStream()` over the
page ring, so contiguous-block callers need not know about pages.

## Migration from `audio_sonic`

| Stock element | Pyramidic element |
|---|---|
| `sonic_init(&cfg)` | `pyramidic_element_init(&cfg)` |
| `DEFAULT_SONIC_CONFIG()` | `DEFAULT_PYRAMIDIC_ELEMENT_CONFIG()` |
| `sonic_set_info(el, rate, ch)` | `pyramidic_element_set_info(el, rate, ch)` |
| `sonic_set_pitch_and_speed_info(el, pitch, speed)` | `pyramidic_element_set_pitch_and_speed_info(el, pitch, speed)` |
| Pipeline tag `"audio_sonic"` | Any tag; the micro-app registers the element as `pyramidic`. |

Most `pyramidic_element_cfg_t` fields keep the stock meaning under flattened
names: `sample_rate` (stock `samplerate`), `channels` (stock `channel`), plus
the same-named `speed`, `pitch`, `task_core`, `task_prio`, `out_rb_size`,
`task_stack`, and `stack_in_ext`; `skip_factor`/`step_factor` are stubs.

## v1 limits

- Pitch shifting is not implemented: pitch is accepted for ADF compatibility (window [0.2, 4.0]) and clamped to 1.0.
- Speed contract: core, PC, and element 0.1x to 64x
  (`pyramidicGetMinSpeed()` / `pyramidicGetMaxSpeed()`;
  `pyramidic_element_get_min_speed()` / `pyramidic_element_get_max_speed()`).
  64x is a safety backstop above the real operating ceiling. The shipped app's ceiling search starts at
  3.2x and clamps its policy maximum to the element max. Accepted rate is
  1–500 kHz; the shipped flavours and validated envelope are 8–96 kHz, one or
  two channels. Compact scheduling is automatic for stereo above 48 kHz;
  overrides can force either path.
- Extreme speeds: the integer Q8 crossfade ratio is 4 at 64x, reaches its last
  nonzero step (1) at 257x, and is 0 above that. When the crossfade collapses to
  zero, the zero-guard advances one period with no output; a 64x run on a slow
  asset can report a short or zero output, expected and not a crash.
- Rate or channel changes on a live stream recreate the engine and drop
  in-flight audio; the resampler field is ignored and chord pitch is unsupported.
- EOF flush ends after 50 consecutive refused zero-byte sink drains (~500 ms at
  100 Hz ticks), so a stalled sink cannot wedge the task. No instrumentation
  hooks are compiled into the shipped component.

## Links

[Root README](../../README.md) · [FAQ](../../FAQ.md) · [Architecture](../../docs/architecture.md) · [Claims](../../docs/claims.md)

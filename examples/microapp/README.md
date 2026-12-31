# Pyramidic micro-app

Version 1.0.0.

A self-contained ESP-IDF/ADF benchmark and usage example: one menuconfig-selected
media flavour per build, running the whole decoder + time-stretcher pipeline on
an ESP32 board with **no DAC or extra peripherals required**.

## What you get

- **Maximum-speed search:** iterative ceiling search over the whole decoder + time-stretcher system, not the DSP core alone.
- **Head-to-head A/B:** `Pyramidic` vs the ESP-ADF `audio_sonic` reference; only the time-stretcher is substituted, all else held equal.
- **Speed and memory:** achieved speed (`full_rtf`), speed ratio, and minimum free heap / largest block per leg; `MICROAPP_AB` is the headline line.
- **Live monitoring and machine-readable output:** boot fingerprint, progress lines, and schema-stable `MICROAPP_*` lines, watchable live or by tooling.

## Overview

It plays a compressed asset embedded in flash through the public ADF pipeline:

```
embed_flash_stream -> Opus/AAC decoder -> Pyramidic or ADF audio_sonic -> PCM5102A I2S
```

No codec chip or DAC is required. The sink is an app-local PCM5102A I2S stream;
it paces at the sample rate and provides the real-time backpressure the search
needs. It runs with the DAC absent; the default pin map and `XSMT` (GPIO 13,
except ESP32-C3: GPIO 10) drive the default PCM5102A wiring. Pin map:
`components/audio_board/board_pins.c`. The Pyramidic element comes from
`components/pyramidic`; the ADF reference is Espressif's `audio_sonic`.

## Pins (per target)

| Target | BCLK | LRCK | DOUT |
| :--- | :--- | :--- | :--- |
| esp32 | 17 | 18 | 19 |
| esp32s2 | 18 | 17 | 16 |
| esp32s3 | 17 | 18 | 19 |
| esp32c3 | 4 | 5 | 6 |
| esp32c6 | 17 | 18 | 19 |

`MICROAPP_PCM5102_XSMT_GPIO` defaults to `13` (except ESP32-C3, where GPIO13
is the SPIWP flash pad and the default is `10`; `-1` opts out and leaves the
line untouched). A PCM5102A board that exposes XSMT can set a real GPIO; a
board with a floating XSMT may stay muted until the pin is driven or pulled up.

Wiring note: ESP32-S3 shares GPIO19 with USB D-, but the product console is
UART so 17/18/19 are free. ESP32-S2 keeps 18/17/16 because its GPIO19/20 are
USB D+/D-. ESP32-C3 avoids GPIO12-17 (SPI flash) and GPIO18/19 (USB), so it
uses BCLK/LRCK/DOUT 4/5/6 with XSMT on GPIO10.

## Buffering and ownership

The element owns the core input page ring and reads the decoder ring straight
into free page space. Buffering knobs, shipped defaults, and pitch-search
geometry are owned by the [component README](../../components/pyramidic/README.md#buffering-policy);
this app does not duplicate them. The build recipe pins the same fixed values
and forwards them to app and component, so the boot fingerprint cannot disagree
with the build: `PAGE`, `FRAMES`, `RESERVE`, `FEED_MODE`, `WAIT`, `OUT_HALF_W`,
`OUT_START`, `form=unified-pyramid`, `OPUS_IRAM=1/0` (no menuconfig choice for
internal forms). The Pipeline menu has two app-level knobs:
`MICROAPP_INPUT_RESERVE_PAGES` (0–8, default 3; ESP32-S2 ships 1 via
`sdkconfig.defaults.esp32s2`) and `MICROAPP_OPUS_HOT_IRAM` (bool, default on),
alongside the ring sizes. The input page size is fixed at 2,048 bytes and is
shown read-only in menuconfig; each reserve page is 2,048 bytes.
It also fixes compact scheduling: compact (capped synthesis) for stereo above
48 kHz, non-compact otherwise. Hot Opus IRAM placement is a menuconfig switch
(`MICROAPP_OPUS_HOT_IRAM`, default on): `entdec`, `mathops`, and `kiss_fft`
move to IRAM everywhere, and the Xtensa `dsps_dotprod_s16_ae32` leaf moves
only where the archive provides it (not on ESP32-C3/C6); off leaves the same
objects in flash. Placement changes placement only, never output.

## Pipeline rings

The micro-app selects pipeline ring sizes by codec (menuconfig axes under
`Pyramidic micro-app > Pipeline`):

| Codec | Source out | Decoder out | Element out |
| :--- | ---: | ---: | ---: |
| Opus | 4096 | 8192 | 8192 |
| AAC | 4096 | 8192 | 8192 |

ESP32-S2 ships the smaller 1024/4096/2048 rings in both codecs (see
`sdkconfig.defaults.esp32s2`); every other target ships 4096/8192/8192. The
decoder ring bounds each direct-feed
read; core input capacity is sized by the component's page/reserve knobs, not
by the decoder ring. The boot fingerprint prints `rings=src/dec/el`.

## Flavours and media

The sixteen published flavours and their committed C-array headers are in
`../../../assets/` and `main/media/`; the headers are checked in so the example
builds offline. Opus assets are 48 kbps/48 kHz default-application Hybrid (every
packet TOC config 12–15). AAC assets are AAC-LC ADTS with a 128 kbps target at
native rates; the 8 kHz and 16 kHz pairs decode at true 8000/16000 Hz. Long
assets are 90 s excerpts of a public-domain LibriVox recording (section I, male
reader); short assets are about 23 s from `talking.wav`, the public-domain sample
in Bill Cox's Sonic repository. Inventory/hashes: [`assets/README.md`](../../assets/README.md);
rights: [`assets/RIGHTS.md`](../../assets/RIGHTS.md).

## Build and run

Requires ESP-IDF 5.1.6 and an esp-adf v2.7 checkout exported via `ADF_PATH`. The recorded build uses esp-adf v2.7 commit `9cf556de` (submodules `esp-adf-libs` `f1b8cdb`, `esp-sr` `394aae6`).

```sh
cd examples/microapp
export ADF_PATH=/path/to/esp-adf
idf.py set-target esp32      # or esp32s2, esp32s3, esp32c3, esp32c6
idf.py menuconfig            # optional; defaults work
idf.py build
idf.py flash monitor         # add -p <port> to select a serial port
```

The shipped defaults build a release image (dual-core on esp32 and esp32s3;
single-core on esp32s2, esp32c3, esp32c6) with the shipped rings and buffering
shape. The S2 defaults run at 240 MHz with USB-CDC console, a 16 KB
instruction cache and an 8 KB data cache, 1024/4096/2048 rings, the Opus
IRAM placement, and Task WDT disabled (`CONFIG_ESP_TASK_WDT_EN=n`); other targets use their normal UART console. The app prints a boot fingerprint, then
the run. It assumes a 4 MB flash and the shipped partition table (a micro-app
build choice, not a component requirement).

## Output contract

Machine lines are stable at the schema named on each line:

- `MICROAPP_RESULT {...}` — one measured element result: `schema` (`1`),
  `mode`, `flavour`, `codec`, `nominal_rate`, `decoded_rate`, `dsp_rate`,
  `path`, `element`, `target`, `ceiling`, `window_rtf`, `full_rtf`,
  `min_heap_kb`, `min_largest_kb`, `frames`, `wall_us`, `music_info`, `build`.
- `MICROAPP_AB {...}` — **the headline A/B comparison: Pyramidic vs the
  ESP-ADF `audio_sonic` reference**, per flavour. Speed: `pyramidic_target`,
  `pyramidic_ceiling`, `pyramidic_full_rtf`, `adf_target`, `adf_ceiling`,
  `adf_full_rtf`, and `ratio` (Pyramidic achieved speed / ADF achieved speed).
  Memory: `pyramidic_min_heap_kb`, `pyramidic_min_largest_kb`. Plus `mode`,
  `flavour`, `codec`, `nominal_rate`, `dsp_rate`, `path`, and `build`.
- `MICROAPP_CONFIG {...}` — memory geometry (`schema:3`): `mode`, `flavour`,
  `element`, `cpu_mhz`, `icache_kb`, `dcache_kb` (derived from the IDF 5.1.6
  target headers; shared I/D banks are counted on the I side with `dcache_kb`
  = 0, and `-1` only for an unknown target), `psram_kb`, `flash_mb`, `flash` (`mode` = the flash
  driver's runtime read mode from `esp_flash_default_chip->read_mode`,
  `freq_mhz` from Kconfig, `mode_source`/`freq_source` name each source),
  `rings` (`src`/`dec`/`element` bytes), `feed` (`wait_ms`/`mode`/`calls`/
  `bytes`/`dry`/`max_burst`), `output` (`page_frames`/`page_bytes`/`start_pages`/
  `max_pages`/`pages_high`/`pages_alloc`; `max_pages` is 0 = free growth), `core`
  (`w_frames`, `in`/`in_page_bytes`/`in_page_frames`/`in_pages_cfg`/
  `in_pages_cap`/`in_pages_alloc`/`in_pages_high`, `out`/`skip3`/`skipn` bytes,
  `budget_frames`, `gs`), `heap_kb`, `largest_kb`. Single mode prints it once
  with its `RESULT`; A/B prints one (the Pyramidic leg's snapshot) after the
  `AB` verdict — both legs share flavour geometry. `heap`/`largest` are the
  peak-pressure moment; failed legs print it ahead of their `ERROR`.
- `MICROAPP_ERROR {...}` — `mode`, `element`, `flavour`, `rc`.
- `MICROAPP_DONE` — the sequence is complete.

Diagnostics are not a contract: the boot fingerprint, `BEAT` progress lines,
`CLIMB`/`DESCENT`/`RESULT` banners, and the published bench's
`PYRAMIDIC_BENCH:{...}` line. In A/B mode, `MICROAPP_AB` is the line to read:
it puts Pyramidic's achieved speed and memory side by side with the ESP-ADF
`audio_sonic` reference for the same flavour.

A/B is the default and runs in a fixed order: Pyramidic, a 3 s countdown, ADF
audio_sonic, a 3 s countdown, then the `MICROAPP_AB` line and banner. Single
mode runs only the element chosen under `Run > Element`. Pyramidic searches to
its app policy maximum (`MICROAPP_MAX_SPEED`, default 640 tenths = 64.0x),
clamped at run time to the element/core cap; the element contract is 0.1-64x,
and the log prints the element floor plus the core cap. The ADF search is
clamped to the ADF-documented 0.1-8.0x range (esp-adf v2.7 `audio_sonic`).

## Menu layers

- **Run** — mode (`A/B` or `Single`), element for single mode, flavour, start
  speed (tenths, 32 = 3.2x), maximum search speed (tenths, 640 = 64.0x; clamped
  at run time to the element max; upstream reference 20.0x, not a release
  limit), tolerance (tenths of a percent, 35 = 3.5%).
- **Pipeline** — the Opus and AAC ring trios (512–65,536 B),
  `MICROAPP_INPUT_RESERVE_PAGES` (0–8, default 3; ESP32-S2 default 1; input
  page size fixed at 2,048 B and shown read-only), and `MICROAPP_OPUS_HOT_IRAM`
  (default on; single switch for placing the hot Opus codec objects in IRAM).
- **Board** — PCM5102A XSMT GPIO.
- **Diagnostics** — heartbeat (default on).

## Measurement note

The app reports the achieved maximum, never an estimate. Each run samples a
1 s settle then a 5 s window when the asset outlasts the sample (settle + window
plus a 0.25 s guard); a shorter asset is played fully from the start, and an
unknown length always plays fully. In the fine search a sample that holds within
tolerance continues in the same pipeline run to full evaluation; a miss descends.
The search rises in 1.0x steps and never runs above the configured maximum
(`MICROAPP_MAX_SPEED`, tenths; default 640 = 64.0x, clamped at run time to the
element/core cap); the start is clamped to it, the log prints `from X to Y`, and
a ceiling equal to the cap logs that the true ceiling is above it (a cap hit is
a bound, not a measured ceiling). In A/B mode the ADF search maximum is 8.0x
(the 0.1-8.0x range esp-adf v2.7 `audio_sonic` documents), clamped and logged
separately; Pyramidic keeps 64.0x.

At extreme speeds the integer Q8 crossfade ratio is 4 at 64x, reaches its last
nonzero step (1) at 257x, and is 0 above that. When the crossfade collapses to
zero, the zero-guard advances one period with no output; a 64x run on a slow
asset can therefore report a short or zero output, expected and not a crash.
The 90 s long assets sample in the 5 s window below about 14.4x; at the top of
the search the asset-fit rule plays them fully (`full playback`); `full_rtf` is
the full-playback achieved value.

One run per build and config; no hardware-counter sampling. Minimum heap is
sampled once per second; the position poll stays at 10 ms. The final banner
carries one end line — `flash QIO / 80MHz (mode: driver, freq: build)` — with
the driver's runtime read mode and the Kconfig frequency; the boot banner's
`SPI Mode` remains the cross-check, and `MICROAPP_CONFIG` reports both. The ADF
reference is attempted at every rate, including above 48 kHz; the beat's `FPOS`
field reports the source element's decoded-input progress. QIO is the shipped
flash mode on all five supported targets.

## Troubleshooting

- **`ADF_PATH` not set** — export the esp-adf v2.7 checkout before configuring.
- **First build takes several minutes** — ADF and the decoder libraries compile
  once per build directory.
- **No audio** — check the pin table, the PCM5102A wiring, and XSMT; the
  default is GPIO 13 (ESP32-C3: GPIO 10), and with XSMT at `-1` a board with a floating XSMT may
  stay muted.
- **`MICROAPP_ERROR`** — the run could not complete (no audio arrived, a
  pipeline element failed, or the ceiling search failed). The `rc` field and
  preceding warning lines say which stage failed.
- **Channel mismatch warning** — the asset decoded to a different channel count
  than the flavour table expects; the DSP cannot change channels after open.
- **S2 console** — the S2 image uses USB-CDC; use that port, not the UART header.

## Claims

Claim rules, harness, scope, and status live in [`docs/claims.md`](../../docs/claims.md).
This page publishes no throughput numbers; any
figure in a log is a local measurement, not a release claim.

## Links

[Root README](../../README.md) · [Component README](../../components/pyramidic/README.md) · [Assets README](../../assets/README.md) · [Rights](../../assets/RIGHTS.md) · [Claims](../../docs/claims.md)

## Licence

Apache-2.0. The upstream library keeps Bill Cox's copyright and licence notice;
see the repository `LICENSE` and `NOTICE`.

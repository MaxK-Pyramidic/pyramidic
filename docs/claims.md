# Claims

Copyright (c) 2026 ***MaxK***. Licensed under the Apache License 2.0.

Measured throughput, time-accuracy, and internal SRAM claims for `Pyramidic`
1.0.0. Headline claims come first; the full 16-flavour matrix, full
time-accuracy tables, board roster, method, and rules follow below. Every
number traces to [`claims-evidence/`](./claims-evidence/README.md).

Related documents: [root README](../README.md),
[micro-app README](../examples/microapp/README.md),
[component README](../components/pyramidic/README.md), [FAQ](../FAQ.md),
[evidence bundle](./claims-evidence/README.md).

## Speed — single-core throughput (**RTF**, `Pyramidic` / ADF audio_sonic, 23.2 s stereo `talking.wav` from [Sonic](https://github.com/waywardgeek/sonic) repo)

| Board | opus_48k | aac_44k1 | aac_96k |
|---|---|---|---|
| ESP32 | 2.562 / 2.186 (**+17.2%**) | 6.466 / 4.244 (**+52.4%**) | 3.523 / 2.125 (**+65.8%**) |
| ESP32-S2 | 2.608 / 2.292 (**+13.8%**) | 6.264 / fail† | 3.343 / fail† |
| ESP32-S3 | 3.452 / 2.835 (**+21.8%**) | 9.280 / 5.567 (**+66.7%**) | 5.070 / 2.731 (**+85.6%**) |
| ESP32-C3 | 2.286 / 1.692 (**+35.1%**) | 4.265 / 2.361 (**+80.6%**) | 2.219 / 1.383 (**+60.4%**) |
| ESP32-C6 | 2.463 / 2.145 (**+14.8%**) | 5.212 / 3.753 (**+38.9%**) | 2.806 / 1.909 (**+47.0%**) |

**Decoder + `Pyramidic` vs decoder + ESP-ADF audio_sonic maximum achieved
single-core speed (real-time factor, `full_rtf`)** on the shipped configuration
(all pipeline tasks pinned to core 0; higher is faster; one run per cell; %
faster shown for `Pyramidic`). Encoded as **Opus Hybrid** (48 kbps, 48 kHz)
and **AAC-LC** (ADTS, 128 kbps target) from the 23.2 s stereo `talking.wav`
asset in Bill Cox's [`waywardgeek/sonic`](https://github.com/waywardgeek/sonic)
repository.

> [!NOTE]
> **Full-pipeline (`decoder + time-stretcher`) speed, not isolated DSP speed.**
> On a single core, the compressed audio decoder — especially Opus Hybrid —
> carries the heavier share of CPU work, and both legs run the exact same
> decoder. Every CPU cycle cut from the time-stretcher goes directly into
> driving the decoder at a higher **RTF**, so a +14–35% end-to-end gain on Opus
> 48 kHz (or +39–86% on 44.1–96 kHz AAC-LC) represents a substantially larger
> CPU reduction inside the time-stretcher itself.

**†** = ESP32-S2 AAC stereo ≥44.1 kHz: `Pyramidic` completed (value shown);
in the ADF audio_sonic A/B leg the pipeline failed to initialize
(`AAC_DECODER: Failed to initialize` / `AEL_STATUS_ERROR_OPEN,-1`,
`MICROAPP_ERROR rc=-1`, tight ESP32-S2 heap headroom). No ADF audio_sonic speed
exists for these cells.

## Time accuracy — length error (**ms**, `Pyramidic` / upstream Sonic (Bill Cox's PC library), 120.0 s stereo)

| Rate (stereo) | 1.5x | 2.0x | 2.5x | 3.0x |
|---|---|---|---|---|
| 44.1 kHz | 0.000 / -7.324 | +0.045 / -32.290 | -0.045 / -133.878 | -0.068 / -91.224 |
| 48 kHz | -0.021 / -6.604 | 0.000 / -73.979 | -0.042 / -70.708 | -0.021 / -4.479 |

Output length error in **ms** (`Pyramidic` / upstream Sonic — Bill Cox's PC
library, commit `b93885d`) on a **120.0 s** synthetic stereo A/V flash-click
sync stream (a 50 ms 1 kHz audio click every 5 s paired with video flashes;
ideal output: 80.0 s / 60.0 s / 48.0 s / 40.0 s; closer to `0` is better;
descriptive only, not a guarantee for all content). Click-to-flash offset,
drift, full 8–96 kHz, and real-speech results are in the supporting tables
below and in [`claims-evidence/time-accuracy/`](./claims-evidence/time-accuracy/).

## Internal SRAM minima (no PSRAM)

### Minimum free SRAM heap (**KB**, `Pyramidic` / ADF audio_sonic, 23.2 s stereo)

| Board | opus_48k | aac_44k1 | aac_96k |
|---|---|---|---|
| ESP32 | 92 / 89 (**+3**) | 78 / 74 (**+4**) | 67 / 49 (**+18**) |
| ESP32-S2 | 37 / 27 (**+10**) | 20 / fail† | 9 / fail† |
| ESP32-S3 | 119 / 113 (**+6**) | 102 / 97 (**+5**) | 91 / 72 (**+19**) |
| ESP32-C3 | 104 / 101 (**+3**) | 90 / 86 (**+4**) | 73 / 61 (**+12**) |
| ESP32-C6 | 242 / 239 (**+3**) | 227 / 223 (**+4**) | 216 / 198 (**+18**) |

### Minimum largest `CONTIGUOUS` free SRAM block (**KB**, `Pyramidic` / ADF audio_sonic, 23.2 s stereo)

| Board | opus_48k | aac_44k1 | aac_96k |
|---|---|---|---|
| ESP32 | 84 / 64 (**+20**) | 56 / 56 (0) | 40 / 22 (**+18**) |
| ESP32-S2 | 14 / 7 (**+7**) | 12 / fail† | 5 / fail† |
| ESP32-S3 | 86 / 74 (**+12**) | 72 / 63 (**+9**) | 55 / 30 (**+25**) |
| ESP32-C3 | 76 / 68 (**+8**) | 58 / 58 (0) | 52 / 24 (**+28**) |
| ESP32-C6 | 224 / 212 (**+12**) | 212 / 196 (**+16**) | 200 / 172 (**+28**) |

Lowest free internal SRAM heap and lowest largest `CONTIGUOUS` free SRAM block
sampled during playback — **no PSRAM used** (`MICROAPP_RESULT` in
`claims-evidence/cells/<board>/<flavour>/summary.txt`; deltas show
`Pyramidic` advantage in **KB** over ADF audio_sonic). Boot free internal
SRAM (**KB**): ESP32 **292**, ESP32-S2 **216**, ESP32-S3 **316**, ESP32-C3
**304**, ESP32-C6 **441** — which is why ESP32-C6 sits higher in absolute
**KB**. The `Pyramidic` advantage scales cleanly with sample rate across
all boards (up to **+18–19 KB** free SRAM and **+18–28 KB** larger `CONTIGUOUS`
SRAM block at 96 kHz, while keeping ESP32-S2 alive where ADF audio_sonic fails
to open†). Full per-board 16-flavour minima:
[`claims-evidence/memory.csv`](./claims-evidence/memory.csv).

---

## Full speed matrix — all 16 flavours (**RTF**, `Pyramidic` / ADF audio_sonic, 23.2 s short & 90.0 s long)

### Stereo (14 flavours, 96 kHz → 8 kHz)

| Flavour | ESP32 | ESP32-S2 | ESP32-S3 | ESP32-C3 | ESP32-C6 |
|---|---|---|---|---|---|
| `aac_96k_stereo` | 3.523 / 2.125 | 3.343 / fail† | 5.070 / 2.731 | 2.219 / 1.383 | 2.806 / 1.909 |
| `aac_long_96k_stereo` | 3.512 / 2.190 | 3.314 / fail† | 5.009 / 2.868 | 2.204 / 1.422 | 2.800 / 1.979 |
| `aac_88k2_stereo` | 3.804 / 2.309 | 3.563 / fail† | 5.458 / 2.973 | 2.392 / 1.467 | 3.019 / 2.069 |
| `aac_long_88k2_stereo` | 3.853 / 2.396 | 3.550 / fail† | 5.370 / 3.122 | 2.384 / 1.502 | 3.043 / 2.134 |
| `opus_48k_stereo` | 2.562 / 2.186 | 2.608 / 2.292 | 3.452 / 2.835 | 2.286 / 1.692 | 2.463 / 2.145 |
| `opus_long_48k_stereo` | 2.559 / 2.226 | 2.618 / 2.331 | 3.430 / 2.903 | 2.279 / 1.724 | 2.480 / 2.199 |
| `aac_44k1_stereo` | 6.466 / 4.244 | 6.264 / fail† | 9.280 / 5.567 | 4.265 / 2.361 | 5.212 / 3.753 |
| `aac_long_44k1_stereo` | 6.434 / 4.422 | 6.231 / fail† | 9.096 / 5.931 | 4.227 / 2.456 | 5.128 / 3.876 |
| `aac_22k05_stereo` | 11.242 / 7.670 | 10.597 / 7.920 | 13.706 / 7.869 | 7.374 / 3.949 | 8.696 / 6.609 |
| `aac_long_22k05_stereo` | 10.684 / 7.671 | 10.356 / 7.956 | 14.610 / 7.968 | 7.088 / 4.127 | 8.467 / 6.678 |
| `aac_16k_stereo` | 9.798 / 8.031 | 12.656 / 7.964 | 11.829 / 8.029 | 9.166 / 5.241 | 10.399 / 7.945 |
| `aac_long_16k_stereo` | 11.983 / 7.970 | 11.996 / 7.971 | 15.996 / 7.969 | 8.632 / 5.416 | 9.819 / 7.944 |
| `aac_8k_stereo` | 8.851 / 8.036 | 7.850 / 7.639 | 8.950 / 8.032 | 8.843 / 8.049 | 8.837 / 8.049 |
| `aac_long_8k_stereo` | 18.392 / 7.930 | 20.224 / 7.959 | 21.414 / 7.959 | 14.776 / 7.897 | 16.353 / 7.938 |

### Mono (2 flavours, 48 kHz → 44.1 kHz)

| Flavour | ESP32 | ESP32-S2 | ESP32-S3 | ESP32-C3 | ESP32-C6 |
|---|---|---|---|---|---|
| `opus_long_48k_mono` | 3.796 / 3.247 | 3.943 / 3.483 | 5.210 / 4.371 | 2.985 / 2.583 | 3.196 / 3.078 |
| `aac_long_44k1_mono` | 9.014 / 6.360 | 8.693 / 6.568 | 13.306 / 7.994 | 6.015 / 4.201 | 7.621 / 5.843 |

Each cell shows **decoder + `Pyramidic` / decoder + ESP-ADF audio_sonic**
maximum achieved single-core speed (`full_rtf`; all tasks pinned to core 0;
**Opus Hybrid** 48 kbps and **AAC-LC** ADTS 128 kbps target; short assets
23.2 s from `talking.wav`, `_long_` assets 90.0 s from LibriVox; ADF
audio_sonic caps at 8.0x on several low-rate flavours). **†** = ESP32-S2 AAC
stereo ≥44.1 kHz (6 cells): `Pyramidic` completed; ADF audio_sonic A/B leg
failed to initialize (`AEL_STATUS_ERROR_OPEN,-1`, `rc=-1`).

Full rows including asked/target speed, ceiling, window, ratio, and per-board
configuration: [`claims-evidence/throughput.csv`](./claims-evidence/throughput.csv).
Per-cell device summaries and check logs: [`claims-evidence/cells/`](./claims-evidence/cells/).

## Full time-accuracy summary (PC, 8–96 kHz)

### A/V flash-click sync — 44.1 kHz (120.0 s, stereo & mono)

| Engine | Worst final offset (**ms**) | Worst drift (**ms/min**) | Worst length error (**ms**) |
|---|---:|---:|---:|
| `Pyramidic` | +0.771 | -0.371 | -0.068 |
| upstream Sonic (Bill Cox's PC library) | -125.692 | -163.470 | -134.422 |

### A/V flash-click sync — 8–96 kHz (120.0 s, all 7 rates)

| Engine | Worst final offset (**ms**) | Worst drift (**ms/min**) | Worst length error (**ms**) |
|---|---:|---:|---:|
| `Pyramidic` | +0.771 | -0.929 | -0.079 |
| upstream Sonic (Bill Cox's PC library) | -690.250 | -899.949 | -725.000 |

### Real speech length — 8–96 kHz (**ms**, 72.7 s, worst across all 7 rates)

| Engine | 1.5x | 2.0x | 2.5x | 3.0x | Worst |
|---|---:|---:|---:|---:|---:|
| `Pyramidic` | -0.062 | +0.068 | -0.125 | +0.106 | -0.125 |
| upstream Sonic (Bill Cox's PC library) | -11.812 | -17.438 | -181.625 | -137.250 | -181.625 |

Worst case across 1.5x, 2.0x, 2.5x, and 3.0x against upstream Sonic (Bill
Cox's PC library, commit `b93885d`). The **A/V flash-click sync** test pairs a
120.0 s 30 fps video flash with a 50 ms 1 kHz audio click every 5 s (24 pairs)
to measure click-to-flash offset, drift, and total output length error across
all 7 rates (8, 16, 22.05, 44.1, 48, 88.2, and 96 kHz; upstream Sonic drifted
above 2x, worst `-725.000 ms` at 8 kHz 2.5x). Full CSVs and summary:
[`claims-evidence/time-accuracy/`](./claims-evidence/time-accuracy/) (see
[`findings.md`](./claims-evidence/time-accuracy/findings.md)).

## Board roster

The roster is the single declaration of which board goes with which chip.
Every throughput row refers to it and carries both its board and its chip.

| Board | Chip | CPU | I/D cache (**KB**) | Rings src/dec/el (**B**) | Pins BCLK/LRCK/DOUT (XSMT) |
|---|---|---:|---:|---|---|
| ESP32 | ESP32-D0WD-V3 (classic) | 240 MHz | 32/0 | 4096/8192/8192 | 17/18/19 (13) |
| ESP32-S2 | ESP32-S2 | 240 MHz | 16/8 | 1024/4096/2048 | 18/17/16 (13) |
| ESP32-S3 | ESP32-S3 (QFN56) | 240 MHz | 32/64 | 4096/8192/8192 | 17/18/19 (13) |
| ESP32-C3 | ESP32-C3 (QFN32) | 160 MHz | 16/0 | 4096/8192/8192 | 4/5/6 (10) |
| ESP32-C6 | ESP32-C6 (QFN40) | 160 MHz | 16/0 | 4096/8192/8192 | 17/18/19 (13) |

All rows: **Opus Hybrid** (48 kbps) / **AAC-LC** (ADTS, 128 kbps target), QIO
flash at 80 MHz, input page 2,048 B, reserve 3 pages (ESP32-S2: 1 page; Task
WDT disabled via `CONFIG_ESP_TASK_WDT_EN=n`), hot-Opus IRAM on, no PSRAM,
version 1.0.0.

## Claim classes

Two public claim classes are kept separate:

- **Throughput** — how fast can it run? Total system speed, measured on a
  real board as the achieved real-time factor of a full-playback run,
  reported as `full_rtf`. It is strongly dependent on the decoder and the
  source media, so every row names the flavour and full configuration.
- **Time accuracy** — does sped-up audio stay in time with a timeline?
  Measured on PC by comparing the delivered output length with the expected
  length.

A number from one class is never evidence for the other. Search targets,
search ceilings, and window values are method context; they are never the
headline number. No claim number is published before its method completes
and its row carries evidence.

## Harnesses

- **Micro-app A/B:** on-board demonstration and benchmark. It runs the
  `Pyramidic` element and the ESP-ADF audio_sonic reference in sequence on
  the same media flavour with every other pipeline stage held equal (all tasks
  pinned to core 0). Stable machine lines are `MICROAPP_RESULT` (one leg),
  `MICROAPP_AB` (the A/B headline), `MICROAPP_CONFIG` (build, memory, and
  geometry snapshot), `MICROAPP_ERROR`, and `MICROAPP_DONE`. `full_rtf` is the
  achieved full-playback value; `window_rtf` and `ceiling` are context only.
- **PC check:** `make check` compares the CLI output against sealed golden
  MD5 hashes at three speeds and runs boundary cases for crash-freedom. The
  hashes and input hash are in [`assets/goldens.md`](../assets/goldens.md).
  This is a quality check, not a throughput claim.
- **Published bench:** the `pyramidic_bench` component shipped with the
  micro-app is an example instrument; its diagnostic line is not a supported
  public API and carries no API promise.

## Throughput rules

- Matrix: five boards, sixteen published flavours, QIO flash read
  mode (the shipped default), one run per cell.
- The claim is the achieved `full_rtf` only. The asked or target speed is
  shown beside it as context in `throughput.csv` so the tolerance is visible.
  Window values and search ceilings are never headlines.
- Each row carries its configuration: board, chip, CPU frequency, I-cache,
  D-cache, flash read mode, ring sizes, pins, no PSRAM, and the release
  version.
- Results are board-scoped, not only chip-scoped. The board-to-chip roster is
  declared once above; a board absent from the roster is unsupported and is
  never estimated from another board.
- `QIO` is the shipped default. Rows are published only where that board and
  mode were qualified; an unqualified row stays unsupported.
- Shipped configuration for every row above: QIO flash read at 80 MHz, input
  page 2,048 bytes (fixed), input reserve 3 pages (ESP32-S2: 1 page),
  hot-Opus IRAM placement on, no PSRAM, version 1.0.0.

## Time-accuracy rules

- Method: measure the delivered output length and compare it with the
  expected length for the input and speed. This is a PC-only comparison
  against a pinned upstream Sonic (Bill Cox's PC library) reference at 1.5x,
  2.0x, 2.5x, and 3.0x; A/V flash-click sync and output-length measurements are
  reported descriptively.
- Results are descriptive and are not a guarantee for all content.

## Provenance

Every published row carries its configuration and its evidence record (log
and config for throughput; method report for time accuracy). A number without
that pair is not a claim and is not published. When evidence is missing, the
row stays empty or unsupported; it is never inferred from a nearby board,
flavour, or speed. The bundle's
[source map](./claims-evidence/README.md#canonical-source-map) names the one
canonical measurement campaign for each board.

## Non-claims

This document and the public docs make no roadmap promise, no release
timeline, and no support or response-time contract. Nothing is extrapolated
from a similar board, flavour, or speed. Search ceilings, window values, and
individual log figures are local observations or method context, not release
claims.

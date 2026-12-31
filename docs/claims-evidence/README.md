# Claims evidence bundle

Copyright (c) 2026 ***MaxK***. Licensed under the Apache License 2.0.

This folder is the public evidence backing the numbers in
[`../claims.md`](../claims.md). It carries the measured rows, the per-cell
device summaries and check logs, and the time-accuracy reports. Every claim
number traces to a row here.

## Method

- **Harness:** the micro-app A/B benchmark (`examples/microapp`) runs the
  `Pyramidic` element and the ESP-ADF `audio_sonic` reference in sequence on the
  same media flavour with every other pipeline stage held equal. One run per
  cell; no repeats.
- **Headline number:** the achieved full-playback speed, `full_rtf`, printed in
  `MICROAPP_RESULT` and `MICROAPP_AB`. Asked speed, search ceiling, window
  value, and the ADF reference result are context columns in `throughput.csv`;
  they are not claim headlines.
- **Shipped configuration (all rows):** QIO flash read at 80 MHz, input page
  2,048 bytes (fixed), input reserve 3 pages (ESP32-S2: 1 page; Task WDT
  disabled via `CONFIG_ESP_TASK_WDT_EN=n`), hot-Opus IRAM placement on;
  per-board CPU frequency, cache sizes, ring sizes, and pins are in
  `throughput.csv`. No PSRAM.
- **Matrix:** five boards, sixteen published flavours, one cell per
  board/flavour pair (80 cells total).

## Files

| Path | Content |
|---|---|
| `throughput.csv` | 80 canonical rows: 74 `PASS` and 6 `FAIL-diagnostic` (†). Headline `pyramidic_full_rtf`; context columns for asked/ceiling/window/ADF and full configuration; pointer to the cell logs. |
| `memory.csv` | Per-board minimum free heap and largest free block (KB) over the stated cell basis, for the Pyramidic and ADF legs. |
| `time-accuracy/` | PC time-accuracy reports: `findings.md`, `marker-report.csv`, `rate-report.csv`, `rate-length-check.csv`. Descriptive only. |
| `cells/<board>/<flavour>/` | Canonical per-cell `summary.txt` (selected device lines including `MICROAPP_RESULT`, `MICROAPP_AB`, `MICROAPP_CONFIG`) and `verify.log` (the harness check record). |

### `throughput.csv` columns

`board`, `chip`, `flavour`, `status` (`PASS` or `FAIL-diagnostic`),
`pyramidic_full_rtf`, `asked_target_ctx`, `ceiling_ctx`, `window_rtf_ctx`,
`adf_full_rtf_ctx`, `ratio_ctx`, `cpu_mhz`, `icache_kb`, `dcache_kb`,
`flash_mode`, `flash_mhz`, `rings` (`src/dec/element` bytes), `input_page_bytes`,
`input_reserve_pages`, `hot_opus_iram`, `pins_bclk_lrck_dout`, `xsmt_gpio`,
`summary_log`, `verify_log`, `note`.

### `memory.csv` columns

`board`, `pyramidic_basis`, `pyramidic_cells`, `pyramidic_min_heap_kb`,
`pyramidic_min_largest_kb`, `adf_basis`, `adf_cells`, `adf_min_heap_kb`,
`adf_min_largest_kb`, `note`.

For ESP32-S2 the Pyramidic minima use all 16 Pyramidic-completed cells (10
`PASS` + 6 †); the ADF minima use the 10 `PASS` cells only, because the ADF leg
never produced a result in the † cells.

## Canonical source map

Each canonical row comes from exactly one measurement run; superseded and
diagnostic attempts are not second claims.

| Board | Canonical run | Rows |
|---|---|---|
| ESP32 | v1.0.0 release run | 16 `PASS` |
| ESP32-S2 | v1.0.0 pin-fix run | 10 `PASS` + 6 † |
| ESP32-C3 | v1.0.0 pin-fix run (flash-safe pin configuration) | 16 `PASS` |
| ESP32-S3 | v1.0.0 uniform-IRAM run | 16 `PASS` |
| ESP32-C6 | v1.0.0 uniform-IRAM run | 16 `PASS` |

- The ESP32-S3 and ESP32-C6 rows supersede an earlier run recorded before the
  hot-Opus IRAM placement became uniform across targets.
- The ESP32-C3 rows use the shipped flash-safe pin configuration (BCLK/LRCK/DOUT
  4/5/6, XSMT 10); an earlier attempt on SPI-flash pads failed and is excluded.
- All 80 canonical captures were recorded under the identical shipped hot-Opus
  IRAM ON defaults immediately before the `OPUS_IRAM=1/0` token was added to
  the boot fingerprint line; the later menuconfig toggle defaults to ON and
  produces the same placement.
- On ESP32-S2, USB-CDC serial startup misses the ROM ELF-SHA banner, so the
  verifier logs print `boot=?` and attribute the binary via the app's `build=`
  line instead; the `esp32s2/aac_44k1_stereo` diagnostic capture also omits a
  post-run reconnect check record.
- The 6 ESP32-S2 † cells (`aac_44k1_stereo`, `aac_88k2_stereo`,
  `aac_96k_stereo`, and the three matching long flavours) are diagnostic:
  the Pyramidic leg completed with a full `MICROAPP_RESULT`, then the ADF
  `audio_sonic` leg failed (`rc=-1`). The cell status is `FAIL-diagnostic`;
  the Pyramidic `full_rtf` is shown with † and no ADF value exists.
- † cell captures come from the diagnostic rerun (`summary.txt` and
  `verify.log`); their `verify.log` is the diagnostic check record and reports
  `CELL_VERIFY: FAIL` because the ADF leg is missing, while the included
  `MICROAPP_RESULT` carries the Pyramidic leg's `full_rtf`.

## Cleanup rules

Only the canonical summaries and verify records ship here. Full monitor,
flash, and reconnect logs, local paths, serial device names, board
identifiers, and build scratch paths are removed from this bundle; they stay
in the maintainers' private records. The bundle is checked for these patterns
before release.

## Cell index (80 cells)

Each cell links to its `summary.txt` and `verify.log` under
`cells/<board>/<flavour>/`. `†` marks a `FAIL-diagnostic` cell.

| Board | Flavour | `pyramidic_full_rtf` | Status | Files |
|---|---|---:|---|---|
| **esp32** | | | | |
| | `opus_48k_stereo` | 2.562 | PASS | [summary](cells/esp32/opus_48k_stereo/summary.txt) · [verify](cells/esp32/opus_48k_stereo/verify.log) |
| | `aac_8k_stereo` | 8.851 | PASS | [summary](cells/esp32/aac_8k_stereo/summary.txt) · [verify](cells/esp32/aac_8k_stereo/verify.log) |
| | `aac_16k_stereo` | 9.798 | PASS | [summary](cells/esp32/aac_16k_stereo/summary.txt) · [verify](cells/esp32/aac_16k_stereo/verify.log) |
| | `aac_22k05_stereo` | 11.242 | PASS | [summary](cells/esp32/aac_22k05_stereo/summary.txt) · [verify](cells/esp32/aac_22k05_stereo/verify.log) |
| | `aac_44k1_stereo` | 6.466 | PASS | [summary](cells/esp32/aac_44k1_stereo/summary.txt) · [verify](cells/esp32/aac_44k1_stereo/verify.log) |
| | `aac_88k2_stereo` | 3.804 | PASS | [summary](cells/esp32/aac_88k2_stereo/summary.txt) · [verify](cells/esp32/aac_88k2_stereo/verify.log) |
| | `aac_96k_stereo` | 3.523 | PASS | [summary](cells/esp32/aac_96k_stereo/summary.txt) · [verify](cells/esp32/aac_96k_stereo/verify.log) |
| | `opus_long_48k_stereo` | 2.559 | PASS | [summary](cells/esp32/opus_long_48k_stereo/summary.txt) · [verify](cells/esp32/opus_long_48k_stereo/verify.log) |
| | `opus_long_48k_mono` | 3.796 | PASS | [summary](cells/esp32/opus_long_48k_mono/summary.txt) · [verify](cells/esp32/opus_long_48k_mono/verify.log) |
| | `aac_long_8k_stereo` | 18.392 | PASS | [summary](cells/esp32/aac_long_8k_stereo/summary.txt) · [verify](cells/esp32/aac_long_8k_stereo/verify.log) |
| | `aac_long_16k_stereo` | 11.983 | PASS | [summary](cells/esp32/aac_long_16k_stereo/summary.txt) · [verify](cells/esp32/aac_long_16k_stereo/verify.log) |
| | `aac_long_22k05_stereo` | 10.684 | PASS | [summary](cells/esp32/aac_long_22k05_stereo/summary.txt) · [verify](cells/esp32/aac_long_22k05_stereo/verify.log) |
| | `aac_long_44k1_stereo` | 6.434 | PASS | [summary](cells/esp32/aac_long_44k1_stereo/summary.txt) · [verify](cells/esp32/aac_long_44k1_stereo/verify.log) |
| | `aac_long_88k2_stereo` | 3.853 | PASS | [summary](cells/esp32/aac_long_88k2_stereo/summary.txt) · [verify](cells/esp32/aac_long_88k2_stereo/verify.log) |
| | `aac_long_96k_stereo` | 3.512 | PASS | [summary](cells/esp32/aac_long_96k_stereo/summary.txt) · [verify](cells/esp32/aac_long_96k_stereo/verify.log) |
| | `aac_long_44k1_mono` | 9.014 | PASS | [summary](cells/esp32/aac_long_44k1_mono/summary.txt) · [verify](cells/esp32/aac_long_44k1_mono/verify.log) |
| **esp32s2** | | | | |
| | `opus_48k_stereo` | 2.608 | PASS | [summary](cells/esp32s2/opus_48k_stereo/summary.txt) · [verify](cells/esp32s2/opus_48k_stereo/verify.log) |
| | `aac_8k_stereo` | 7.850 | PASS | [summary](cells/esp32s2/aac_8k_stereo/summary.txt) · [verify](cells/esp32s2/aac_8k_stereo/verify.log) |
| | `aac_16k_stereo` | 12.656 | PASS | [summary](cells/esp32s2/aac_16k_stereo/summary.txt) · [verify](cells/esp32s2/aac_16k_stereo/verify.log) |
| | `aac_22k05_stereo` | 10.597 | PASS | [summary](cells/esp32s2/aac_22k05_stereo/summary.txt) · [verify](cells/esp32s2/aac_22k05_stereo/verify.log) |
| | `aac_44k1_stereo` | 6.264† | FAIL-diagnostic | [summary](cells/esp32s2/aac_44k1_stereo/summary.txt) · [verify](cells/esp32s2/aac_44k1_stereo/verify.log) |
| | `aac_88k2_stereo` | 3.563† | FAIL-diagnostic | [summary](cells/esp32s2/aac_88k2_stereo/summary.txt) · [verify](cells/esp32s2/aac_88k2_stereo/verify.log) |
| | `aac_96k_stereo` | 3.343† | FAIL-diagnostic | [summary](cells/esp32s2/aac_96k_stereo/summary.txt) · [verify](cells/esp32s2/aac_96k_stereo/verify.log) |
| | `opus_long_48k_stereo` | 2.618 | PASS | [summary](cells/esp32s2/opus_long_48k_stereo/summary.txt) · [verify](cells/esp32s2/opus_long_48k_stereo/verify.log) |
| | `opus_long_48k_mono` | 3.943 | PASS | [summary](cells/esp32s2/opus_long_48k_mono/summary.txt) · [verify](cells/esp32s2/opus_long_48k_mono/verify.log) |
| | `aac_long_8k_stereo` | 20.224 | PASS | [summary](cells/esp32s2/aac_long_8k_stereo/summary.txt) · [verify](cells/esp32s2/aac_long_8k_stereo/verify.log) |
| | `aac_long_16k_stereo` | 11.996 | PASS | [summary](cells/esp32s2/aac_long_16k_stereo/summary.txt) · [verify](cells/esp32s2/aac_long_16k_stereo/verify.log) |
| | `aac_long_22k05_stereo` | 10.356 | PASS | [summary](cells/esp32s2/aac_long_22k05_stereo/summary.txt) · [verify](cells/esp32s2/aac_long_22k05_stereo/verify.log) |
| | `aac_long_44k1_stereo` | 6.231† | FAIL-diagnostic | [summary](cells/esp32s2/aac_long_44k1_stereo/summary.txt) · [verify](cells/esp32s2/aac_long_44k1_stereo/verify.log) |
| | `aac_long_88k2_stereo` | 3.550† | FAIL-diagnostic | [summary](cells/esp32s2/aac_long_88k2_stereo/summary.txt) · [verify](cells/esp32s2/aac_long_88k2_stereo/verify.log) |
| | `aac_long_96k_stereo` | 3.314† | FAIL-diagnostic | [summary](cells/esp32s2/aac_long_96k_stereo/summary.txt) · [verify](cells/esp32s2/aac_long_96k_stereo/verify.log) |
| | `aac_long_44k1_mono` | 8.693 | PASS | [summary](cells/esp32s2/aac_long_44k1_mono/summary.txt) · [verify](cells/esp32s2/aac_long_44k1_mono/verify.log) |
| **esp32s3** | | | | |
| | `opus_48k_stereo` | 3.452 | PASS | [summary](cells/esp32s3/opus_48k_stereo/summary.txt) · [verify](cells/esp32s3/opus_48k_stereo/verify.log) |
| | `aac_8k_stereo` | 8.950 | PASS | [summary](cells/esp32s3/aac_8k_stereo/summary.txt) · [verify](cells/esp32s3/aac_8k_stereo/verify.log) |
| | `aac_16k_stereo` | 11.829 | PASS | [summary](cells/esp32s3/aac_16k_stereo/summary.txt) · [verify](cells/esp32s3/aac_16k_stereo/verify.log) |
| | `aac_22k05_stereo` | 13.706 | PASS | [summary](cells/esp32s3/aac_22k05_stereo/summary.txt) · [verify](cells/esp32s3/aac_22k05_stereo/verify.log) |
| | `aac_44k1_stereo` | 9.280 | PASS | [summary](cells/esp32s3/aac_44k1_stereo/summary.txt) · [verify](cells/esp32s3/aac_44k1_stereo/verify.log) |
| | `aac_88k2_stereo` | 5.458 | PASS | [summary](cells/esp32s3/aac_88k2_stereo/summary.txt) · [verify](cells/esp32s3/aac_88k2_stereo/verify.log) |
| | `aac_96k_stereo` | 5.070 | PASS | [summary](cells/esp32s3/aac_96k_stereo/summary.txt) · [verify](cells/esp32s3/aac_96k_stereo/verify.log) |
| | `opus_long_48k_stereo` | 3.430 | PASS | [summary](cells/esp32s3/opus_long_48k_stereo/summary.txt) · [verify](cells/esp32s3/opus_long_48k_stereo/verify.log) |
| | `opus_long_48k_mono` | 5.210 | PASS | [summary](cells/esp32s3/opus_long_48k_mono/summary.txt) · [verify](cells/esp32s3/opus_long_48k_mono/verify.log) |
| | `aac_long_8k_stereo` | 21.414 | PASS | [summary](cells/esp32s3/aac_long_8k_stereo/summary.txt) · [verify](cells/esp32s3/aac_long_8k_stereo/verify.log) |
| | `aac_long_16k_stereo` | 15.996 | PASS | [summary](cells/esp32s3/aac_long_16k_stereo/summary.txt) · [verify](cells/esp32s3/aac_long_16k_stereo/verify.log) |
| | `aac_long_22k05_stereo` | 14.610 | PASS | [summary](cells/esp32s3/aac_long_22k05_stereo/summary.txt) · [verify](cells/esp32s3/aac_long_22k05_stereo/verify.log) |
| | `aac_long_44k1_stereo` | 9.096 | PASS | [summary](cells/esp32s3/aac_long_44k1_stereo/summary.txt) · [verify](cells/esp32s3/aac_long_44k1_stereo/verify.log) |
| | `aac_long_88k2_stereo` | 5.370 | PASS | [summary](cells/esp32s3/aac_long_88k2_stereo/summary.txt) · [verify](cells/esp32s3/aac_long_88k2_stereo/verify.log) |
| | `aac_long_96k_stereo` | 5.009 | PASS | [summary](cells/esp32s3/aac_long_96k_stereo/summary.txt) · [verify](cells/esp32s3/aac_long_96k_stereo/verify.log) |
| | `aac_long_44k1_mono` | 13.306 | PASS | [summary](cells/esp32s3/aac_long_44k1_mono/summary.txt) · [verify](cells/esp32s3/aac_long_44k1_mono/verify.log) |
| **esp32c3** | | | | |
| | `opus_48k_stereo` | 2.286 | PASS | [summary](cells/esp32c3/opus_48k_stereo/summary.txt) · [verify](cells/esp32c3/opus_48k_stereo/verify.log) |
| | `aac_8k_stereo` | 8.843 | PASS | [summary](cells/esp32c3/aac_8k_stereo/summary.txt) · [verify](cells/esp32c3/aac_8k_stereo/verify.log) |
| | `aac_16k_stereo` | 9.166 | PASS | [summary](cells/esp32c3/aac_16k_stereo/summary.txt) · [verify](cells/esp32c3/aac_16k_stereo/verify.log) |
| | `aac_22k05_stereo` | 7.374 | PASS | [summary](cells/esp32c3/aac_22k05_stereo/summary.txt) · [verify](cells/esp32c3/aac_22k05_stereo/verify.log) |
| | `aac_44k1_stereo` | 4.265 | PASS | [summary](cells/esp32c3/aac_44k1_stereo/summary.txt) · [verify](cells/esp32c3/aac_44k1_stereo/verify.log) |
| | `aac_88k2_stereo` | 2.392 | PASS | [summary](cells/esp32c3/aac_88k2_stereo/summary.txt) · [verify](cells/esp32c3/aac_88k2_stereo/verify.log) |
| | `aac_96k_stereo` | 2.219 | PASS | [summary](cells/esp32c3/aac_96k_stereo/summary.txt) · [verify](cells/esp32c3/aac_96k_stereo/verify.log) |
| | `opus_long_48k_stereo` | 2.279 | PASS | [summary](cells/esp32c3/opus_long_48k_stereo/summary.txt) · [verify](cells/esp32c3/opus_long_48k_stereo/verify.log) |
| | `opus_long_48k_mono` | 2.985 | PASS | [summary](cells/esp32c3/opus_long_48k_mono/summary.txt) · [verify](cells/esp32c3/opus_long_48k_mono/verify.log) |
| | `aac_long_8k_stereo` | 14.776 | PASS | [summary](cells/esp32c3/aac_long_8k_stereo/summary.txt) · [verify](cells/esp32c3/aac_long_8k_stereo/verify.log) |
| | `aac_long_16k_stereo` | 8.632 | PASS | [summary](cells/esp32c3/aac_long_16k_stereo/summary.txt) · [verify](cells/esp32c3/aac_long_16k_stereo/verify.log) |
| | `aac_long_22k05_stereo` | 7.088 | PASS | [summary](cells/esp32c3/aac_long_22k05_stereo/summary.txt) · [verify](cells/esp32c3/aac_long_22k05_stereo/verify.log) |
| | `aac_long_44k1_stereo` | 4.227 | PASS | [summary](cells/esp32c3/aac_long_44k1_stereo/summary.txt) · [verify](cells/esp32c3/aac_long_44k1_stereo/verify.log) |
| | `aac_long_88k2_stereo` | 2.384 | PASS | [summary](cells/esp32c3/aac_long_88k2_stereo/summary.txt) · [verify](cells/esp32c3/aac_long_88k2_stereo/verify.log) |
| | `aac_long_96k_stereo` | 2.204 | PASS | [summary](cells/esp32c3/aac_long_96k_stereo/summary.txt) · [verify](cells/esp32c3/aac_long_96k_stereo/verify.log) |
| | `aac_long_44k1_mono` | 6.015 | PASS | [summary](cells/esp32c3/aac_long_44k1_mono/summary.txt) · [verify](cells/esp32c3/aac_long_44k1_mono/verify.log) |
| **esp32c6** | | | | |
| | `opus_48k_stereo` | 2.463 | PASS | [summary](cells/esp32c6/opus_48k_stereo/summary.txt) · [verify](cells/esp32c6/opus_48k_stereo/verify.log) |
| | `aac_8k_stereo` | 8.837 | PASS | [summary](cells/esp32c6/aac_8k_stereo/summary.txt) · [verify](cells/esp32c6/aac_8k_stereo/verify.log) |
| | `aac_16k_stereo` | 10.399 | PASS | [summary](cells/esp32c6/aac_16k_stereo/summary.txt) · [verify](cells/esp32c6/aac_16k_stereo/verify.log) |
| | `aac_22k05_stereo` | 8.696 | PASS | [summary](cells/esp32c6/aac_22k05_stereo/summary.txt) · [verify](cells/esp32c6/aac_22k05_stereo/verify.log) |
| | `aac_44k1_stereo` | 5.212 | PASS | [summary](cells/esp32c6/aac_44k1_stereo/summary.txt) · [verify](cells/esp32c6/aac_44k1_stereo/verify.log) |
| | `aac_88k2_stereo` | 3.019 | PASS | [summary](cells/esp32c6/aac_88k2_stereo/summary.txt) · [verify](cells/esp32c6/aac_88k2_stereo/verify.log) |
| | `aac_96k_stereo` | 2.806 | PASS | [summary](cells/esp32c6/aac_96k_stereo/summary.txt) · [verify](cells/esp32c6/aac_96k_stereo/verify.log) |
| | `opus_long_48k_stereo` | 2.480 | PASS | [summary](cells/esp32c6/opus_long_48k_stereo/summary.txt) · [verify](cells/esp32c6/opus_long_48k_stereo/verify.log) |
| | `opus_long_48k_mono` | 3.196 | PASS | [summary](cells/esp32c6/opus_long_48k_mono/summary.txt) · [verify](cells/esp32c6/opus_long_48k_mono/verify.log) |
| | `aac_long_8k_stereo` | 16.353 | PASS | [summary](cells/esp32c6/aac_long_8k_stereo/summary.txt) · [verify](cells/esp32c6/aac_long_8k_stereo/verify.log) |
| | `aac_long_16k_stereo` | 9.819 | PASS | [summary](cells/esp32c6/aac_long_16k_stereo/summary.txt) · [verify](cells/esp32c6/aac_long_16k_stereo/verify.log) |
| | `aac_long_22k05_stereo` | 8.467 | PASS | [summary](cells/esp32c6/aac_long_22k05_stereo/summary.txt) · [verify](cells/esp32c6/aac_long_22k05_stereo/verify.log) |
| | `aac_long_44k1_stereo` | 5.128 | PASS | [summary](cells/esp32c6/aac_long_44k1_stereo/summary.txt) · [verify](cells/esp32c6/aac_long_44k1_stereo/verify.log) |
| | `aac_long_88k2_stereo` | 3.043 | PASS | [summary](cells/esp32c6/aac_long_88k2_stereo/summary.txt) · [verify](cells/esp32c6/aac_long_88k2_stereo/verify.log) |
| | `aac_long_96k_stereo` | 2.800 | PASS | [summary](cells/esp32c6/aac_long_96k_stereo/summary.txt) · [verify](cells/esp32c6/aac_long_96k_stereo/verify.log) |
| | `aac_long_44k1_mono` | 7.621 | PASS | [summary](cells/esp32c6/aac_long_44k1_mono/summary.txt) · [verify](cells/esp32c6/aac_long_44k1_mono/verify.log) |

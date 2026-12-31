# Changelog

## 1.0.0 — first public release

`Pyramidic` 1.0.0 is the first public release. It changes playback speed without
changing pitch, from one flat DSP core built in two forms:

- **PC:** `libpyramidic` (static and shared) and the `pyramidic` WAV command-line
  converter.
- **ESP32:** an ESP-IDF/ADF audio element and a self-contained micro-app example
  with a head-to-head A/B benchmark against the ESP-ADF `audio_sonic` reference.

Included in this release:

- **Public API.** One standalone public C header, `pyramidic.h` (Doxygen-documented,
  opaque stream type, C/C++ compatible), installed by the PC library and shared by
  the element. It provides create/destroy, streaming read/write, a paged direct-feed
  path, flush, speed/pitch/volume setters and getters, and `pyramidicInputCapacity()`
  for bounding feed calls. `pyramidicSetQuality()` is a documented no-op; pitch is
  clamped to 1.0.
- **Fixed shipped DSP configuration.** One build recipe configuration with no
  user-facing internal search-form menu and no form selector; the boot fingerprint
  reports the effective geometry. Buffering defaults are one shared shape across
  core, element, and example.
- **ESP32 element.** Paged input with direct feed from the decoder ring, paged
  output with real backpressure, an EOF flush stall guard, and a clean
  migration mapping from the stock `audio_sonic` configuration fields.
- **Micro-app example.** Sixteen published media flavours (Opus Hybrid at 48 kbps /
  48 kHz; AAC-LC ADTS at a 128 kbps target across 8–96 kHz native rates), ceiling
  search, A/B comparison, stable machine-readable `MICROAPP_*` output lines, and
  menuconfig layers for run, pipeline, board, and diagnostics.
- **Supported targets.** ESP32, ESP32-S2, ESP32-S3, ESP32-C3, and ESP32-C6;
  the example uses esp-adf v2.7 and ESP-IDF 5.1.6.
- **Shipped micro-app defaults.** QIO flash read mode on all five supported
  targets; ESP32-S3 defaults to a 32 KB instruction cache and a 64 KB data
  cache; the default recipe places `entdec`, `mathops`, and `kiss_fft` in IRAM
  on every target, plus the Xtensa `dsps_dotprod_s16_ae32` leaf where present.
- **Micro-app config knobs.** Two app-level menuconfig options:
  `MICROAPP_INPUT_RESERVE_PAGES` (0–8, default 3; ESP32-S2 default 1) with the
  input page size fixed at 2,048 bytes and shown read-only; and
  `MICROAPP_OPUS_HOT_IRAM` (default on) as one switch for placing the hot Opus
  codec objects in IRAM (off keeps them in flash; placement only, never
  output). The boot fingerprint reports `OPUS_IRAM=1/0`.
- **Documentation.** The root README routes to the component, micro-app, PC, and
  FAQ documents; media provenance and recipes are in `assets/README.md` and
  `assets/RIGHTS.md`.
- **PC tools.** `make check` verifies the CLI against sealed golden MD5s and
  crash-only boundary cases; golden hashes, input hash, and build flags are in
  `assets/goldens.md`.
- **Media and rights.** Sixteen published flavours are derived from public-domain
  material with reproducible recipes, a SHA-256 inventory, and an explicit
  non-infringement memo in `assets/RIGHTS.md`.
- **Licence and attribution.** Apache License 2.0; upstream Bill Cox Sonic
  attribution and modification notice in `NOTICE`.

Not included in v1.0.0: pitch shifting, resampling, chord pitch, more than two
channels, DAW/plugin or Arduino targets, and any support or roadmap contract.

## Version policy

The first public tag is `1.0.0`. Public releases follow semantic versioning.
Within v1.x the public API is stable; menuconfig keys, shipped defaults, and
example output are best-effort and may change in a minor release, with changes
recorded in this file. Internal pre-publication version labels are not public
versions and do not appear as tags.

## Pre-publication appendix

Short category summary of the private development cycle before 1.0.0. No package
names, internal records, or performance figures are carried here.

- **Brand naming.** Project-owned names were unified under `pyramidic` /
  `PYRAMIDIC_*`; upstream Sonic names remain only where attribution or the ADF
  `audio_sonic` reference requires them.
- **Defaults shape.** Core, element, and example were consolidated onto one
  shipped buffering shape: 2,048 B input page, 3 reserve pages (1 in the
  ESP32-S2 example), automatic output page, 1 start page, atomic feed,
  10 ms wait. The core fallbacks equal the app pins except that ESP32-S2
  reserve; there is no third defaults source.
- **Speed and rate contracts.** Core, PC, and element accept 0.1–64x; 64x is a
  safety backstop, not a board claim. Accepted sample rate is 1–500 kHz with
  8–96 kHz as the shipped envelope. Pitch is accepted for compatibility and
  clamped to 1.0.
- **Decimation and search work.** Decimation ring fills were split into their own
  translation unit; pitch search was consolidated onto one fixed configuration
  (unified geometry at rates of 22.05 kHz and above, a low-rate ladder below) with
  one search/fine kernel and no user-facing internal search choices. The full
  rationale is in the [FAQ](FAQ.md).
- **Fractional-copy and flush accuracy work.** Fractional copy ratios are carried
  in higher precision with remainder carry, and pending copies are credited at
  flush, removing cumulative fractional length bias and tail-sample loss in the
  fractional speed bands.

## Links

[Root README](README.md) · [Claims](docs/claims.md)

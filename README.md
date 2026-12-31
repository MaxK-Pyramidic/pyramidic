# Pyramidic audio time-stretcher

Copyright (c) 2026 ***MaxK***. Licensed under the Apache License 2.0.

Version 1.0.0.

`Pyramidic` is a portable C library to speed up or slow down audio without
changing pitch. Built with microcontroller execution in mind, it is a deep
rework of Bill Cox's [Sonic](https://github.com/waywardgeek/sonic) library
([How does Pyramidic differ from Bill Cox's Sonic?](FAQ.md#how-does-pyramidic-differ-from-bill-coxs-sonic)) for
***stereo and mono*** (no multichannel support), shipped as source code in two
forms from one DSP core.

| form | where | what |
|---|---|---|
| `Pyramidic` for PC | `pc/` | A C library (`libpyramidic`) and the `pyramidic` WAV converter. |
| `Pyramidic` for ESP32 | `components/pyramidic/`, `examples/microapp/` | An audio element for ESP-IDF/ADF pipelines. It sits between a PCM producer element (such as `opus_decoder` or `aac_decoder`) and a sink element (such as `i2s_stream`). Supported targets: ESP32, ESP32-S2, ESP32-S3, ESP32-C3, ESP32-C6. |

PC: [`pc/README.md`](pc/README.md). ESP32: [`component README`](components/pyramidic/README.md) and [`micro-app README`](examples/microapp/README.md) (benchmark and usage example).

Despite no multichannel, resampling, or spectrogram support, `Pyramidic`
offers clear throughput, memory, and time-accuracy benefits on
microcontrollers — see [claims and measured evidence](docs/claims.md).

## Quick start (PC)

```sh
cd pc
make
./pyramidic -s 1.5 ../assets/talking.wav out.wav
```

`-s 1.5` plays 1.5× faster. `make check` verifies the build against the
published golden hashes; see [`pc/README.md`](pc/README.md) and
[`assets/goldens.md`](assets/goldens.md).

## Quick start (ESP32)

```sh
cd examples/microapp
export ADF_PATH=/path/to/esp-adf
idf.py set-target esp32      # or esp32s2, esp32s3, esp32c3, esp32c6
idf.py menuconfig            # optional; defaults work
idf.py build
idf.py flash monitor         # add -p <port> to select a serial port
```

The example plays a compressed flash asset through the ADF pipeline. No codec
chip or DAC is required; optionally attach a PCM5102A I2S board to listen. The
4 MB flash and partition table are example choices, not component requirements.
Pins, media, and the A/B flow: [`examples/microapp/README.md`](examples/microapp/README.md).
The internal DSP configuration is fixed by the build recipe (no internal
search-form menu); the micro-app exposes two app-level knobs (input
reserve pages and hot Opus IRAM placement). The boot fingerprint prints
`form=unified-pyramid` and `OPUS_IRAM=1/0`.

## What v1 does and does not do

- Time-stretching: YES, from slow-down through high speed-up factors, capped
  at the documented maximum (64x; a safety backstop, not a board claim).
- Paged core input and direct feed on ESP32: the element feeds a page ring
  straight from the decoder ring; a public contiguous write is also supported.
- Pitch shifting, resampling, chord pitch: NO, not supported in v1. The controls
  are accepted for compatibility and reported as unsupported; pitch is clamped to 1.0.
- Channels: mono or stereo only; more than two channels is out of scope.
- Memory: internal SRAM only; the page ring is sized in internal SRAM (no PSRAM
  use or requirement).
- Integration: an ESP-ADF audio-pipeline element on ESP32 and a C library/CLI
  on PC; not a DAW plugin and not an Arduino library.
- Support: no support contract; feedback goes through the [issue tracker](https://github.com/MaxK-Pyramidic/pyramidic/issues).

## Envelope summary

- Sample rates: 8–96 kHz is the validated shipped envelope; the core accepts
  1–500 kHz. Contract: [`components/pyramidic/README.md`](components/pyramidic/README.md).
- Speed: PC library, CLI, and ESP32 element 0.1–64x. The 64x cap is
  a safety backstop, not a claim about what any board reaches.

## Stability

Within v1.x the public API is stable: the component's element factory and
setters, and the PC `pyramidic.h` functions. Menuconfig keys, defaults, and
example output are best-effort and may change in a minor release; changes are
recorded in [`CHANGELOG.md`](CHANGELOG.md). Internal headers and the DSP
implementation are free to change.

## Performance claims

`Pyramidic` measures throughput and time accuracy on real boards and on a PC
reference setup. Claim rules, harness, scope, and status live in
[`docs/claims.md`](docs/claims.md); this page
carries no measured number. Rationale: [`docs/architecture.md`](docs/architecture.md).

## Release fingerprint

`MANIFEST.json`, `tree.txt`, and `tree.sha256` are the release fingerprint:
`tree.txt` lists the SHA-256 of every shipped file; sizes are in
`MANIFEST.json`, and `tree.sha256` is the digest of `tree.txt`.
`SOURCE_LOCK`, when present in a maintainers' working tree, is a private-lab
projection record; it is not part of the public release tree, and the three
fingerprint files are regenerated on the final export tree without it.

## Licence and attribution

`Pyramidic` is licensed under the Apache License 2.0; see [`LICENSE`](LICENSE).
It is derived from Bill Cox's Sonic library (distinct from the ESP-ADF
`audio_sonic` reference element); see [`NOTICE`](NOTICE) for the upstream
copyright and licence notice. Sample media under `assets/` is sourced from public-domain material; see
[`assets/RIGHTS.md`](assets/RIGHTS.md) for provenance, Archive.org metadata,
and EU legal notes.

## Questions and feedback

See [`FAQ.md`](FAQ.md). Feedback is welcome through the [issue
tracker](https://github.com/MaxK-Pyramidic/pyramidic/issues); the source is at
<https://github.com/MaxK-Pyramidic/pyramidic>. There is no support contract and no
response-time promise.

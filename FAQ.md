# Pyramidic FAQ

Copyright (c) 2026 ***MaxK***.

`Pyramidic` is a personal project. This FAQ covers the inner features and decisions I
consider important. It is not a support contract and not a roadmap. Questions
and bug reports are welcome through the project's [issue
tracker](https://github.com/MaxK-Pyramidic/pyramidic/issues); there is no promise of a
response time or of future work.

## Using Pyramidic

### What is Pyramidic, in one paragraph?

Pyramidic is a time-stretcher for speech audio: it changes playback speed without changing pitch, shared by an ESP-ADF audio element and a PC library and CLI. It is a personal project at version 1.0.0; see the [root README](README.md) for the two-build overview and the [architecture note](docs/architecture.md) for the design.

### What is in this repository?

The repository ships two builds from one DSP core: the PC library and CLI under `pc/`, and the ESP32/ESP-ADF component plus the micro-app example under `components/pyramidic/` and `examples/microapp/`. Media assets, the architecture and claims docs, and the licence and attribution files sit alongside; the [root README](README.md) has the full map.

### Is it a drop-in replacement for ADF `audio_sonic`?

Near drop-in at the element API: the component mirrors the stock `audio_sonic` config fields and calls, with a short field mapping in the [component README](components/pyramidic/README.md#migration-from-audio_sonic). Some fields (`skip_factor`, `step_factor`, `resample_linear_interpolate`) are accepted but ignored in v1, pitch is clamped to 1.0, and the speed range follows the Pyramidic contract rather than the ADF element's 0.1–8x range. It is not a drop-in promise outside the ESP32 component.

### Which chips, ESP-IDF and ADF versions are supported?

Pyramidic supports ESP32, ESP32-S2, ESP32-S3, ESP32-C3, and ESP32-C6. The example uses ESP-IDF 5.1.6 and the esp-adf v2.7 line; build commands are in the [micro-app README](examples/microapp/README.md#build-and-run).

### Which sample rates are supported?

The validated shipped envelope is 8 kHz to 96 kHz, mono or stereo; the DSP core accepts 1 kHz to 500 kHz. The component contract and per-interface limits are in the [component README](components/pyramidic/README.md#v1-limits).

### What speed range works on each surface (element, core, CLI)?

Every surface accepts the same speed range: 0.1x to 64x on the core, the PC library and CLI, and the ESP32 element. The 64x ceiling is a safety backstop; pitch is clamped to 1.0. See the [component README](components/pyramidic/README.md#v1-limits) and [PC README](pc/README.md).

### Does it change pitch?

No. v1 is a time-stretcher: it changes speed and keeps pitch, and the pitch control is clamped to 1.0. Pitch shifting, resampling, and chord pitch are not implemented; see the [component README](components/pyramidic/README.md#v1-limits).

### How do I use the element in my own ESP32/ADF project?

Add the Pyramidic component to your ESP-IDF/ADF project and require it from `main` (the component requires `audio_pipeline`). Create the element with `DEFAULT_PYRAMIDIC_ELEMENT_CONFIG()`, register it in the pipeline, then call `pyramidic_element_set_info()` and `pyramidic_element_set_pitch_and_speed_info()` after the decoder reports its format and before the pipeline opens. The [component README](components/pyramidic/README.md#integration) has the snippet and field notes.

### How do I build, flash, and monitor the micro-app?

The typical setup is to source your ESP-IDF environment, export `ADF_PATH` to an esp-adf v2.7 checkout, and from `examples/microapp` run `idf.py set-target <chip>`, `idf.py menuconfig` (optional), `idf.py build`, and `idf.py flash monitor` (add `-p <port>` if needed). Copy-pasteable commands and target notes are in the [micro-app README](examples/microapp/README.md#build-and-run).

### Which codecs and demo media flavours ship?

The example ships 16 media flavours: Opus Hybrid at 48 kHz (48 kbps default application) and AAC-LC ADTS at 8–96 kHz (128 kbps target, decoded at the native rate; the 8 kHz and 16 kHz pairs are AAC). Short assets are about 23 s from Bill Cox's public-domain sample; long assets are 90 s excerpts of a public-domain LibriVox recording. Inventory, codec notes, and hashes are in the [assets README](assets/README.md) and [RIGHTS](assets/RIGHTS.md).

### Do I need a DAC or codec chip to run the micro-app example? How do I wire the PCM5102A?

No. The app's sink is an app-local PCM5102A I2S stream that paces at the sample rate and provides the backpressure the run needs; it runs with the DAC absent because XSMT defaults to GPIO 13 (ESP32-C3: GPIO 10; `-1` opts out) and the board pins are the shared DAC wiring. To listen, attach a PCM5102A board; the per-target pin table and wiring notes are in the [micro-app README](examples/microapp/README.md).

### What do A/B mode and the micro-app's output lines mean?

A/B mode runs the Pyramidic element and the ESP-ADF `audio_sonic` reference in sequence and prints both results; it is the default, while single mode runs only the chosen element. The stable machine lines are `MICROAPP_RESULT` (one leg), `MICROAPP_AB` (the A/B headline), `MICROAPP_CONFIG` (build, memory, and geometry snapshot), `MICROAPP_ERROR`, and `MICROAPP_DONE`; banners, progress lines, and the boot fingerprint are diagnostics, not a contract. See the [micro-app README](examples/microapp/README.md#output-contract).

### How much RAM does the ESP32 element use, and which knobs control it?

Memory comes from page rings, not one large buffer: at the shipped defaults the core input pool stays near 10–20 KB across supported rates and channels (capacity is the one-window floor plus reserve pages, at the 2,048 B default page), and the output pool starts with one page and grows only when the consumer falls behind. The input page size is fixed at 2,048 bytes; the reserve pages are a micro-app menuconfig option (`MICROAPP_INPUT_RESERVE_PAGES`, 0–8, default 3; ESP32-S2 1), and output page size and start pages are further build-recipe knobs; lowering them shrinks the footprint at the cost of finer blocks and less burst slack, and the defaults are owned by the [component README](components/pyramidic/README.md#buffering-policy). Measured per-board internal SRAM minima are published in [claims](docs/claims.md#internal-sram-minima-no-psram); see also the [memory model](docs/architecture.md#memory-model).

### How do I build, install, and use the PC library and CLI?

`make` in `pc/` builds the `pyramidic` WAV converter plus static and shared `libpyramidic`; `make install PREFIX=...` installs binaries, headers, and libraries, and the CLI converts 16-bit PCM WAV with `-s` speed. To use the library, include `pyramidic.h` and link `-lpyramidic`; the [PC README](pc/README.md) covers build, install, CLI options, and the full v1 API surface.

### How do I verify the PC build and read the goldens?

From `pc/`, `make check` runs 0.5x, 1.5x, and 3.0x against the sealed golden MD5s, then boundary cases for crash-freedom. Input hash, expected MD5s, commands, and build flags are in [goldens.md](assets/goldens.md); the check procedure is in the [PC README](pc/README.md#check).

## How and why Pyramidic works

### What is time-stretching, and what makes it hard on an embedded pipeline?

Time-stretching changes duration while keeping pitch: to speed speech up, short pieces are removed at pitch-period boundaries and the neighbors are overlapped; to slow it down, an extra period is inserted. On an embedded pipeline the hard parts are finding a stable pitch period cheaply, joining pieces without clicks, and keeping audio flowing in a small fixed memory footprint. The [architecture note](docs/architecture.md#why-time-stretching-is-not-easy) explains this in more detail.

### How does Pyramidic differ from Bill Cox's Sonic?

Pyramidic descends from Bill Cox's Sonic library but is a single flat C source set built by both the ESP32 component and the PC library and CLI, with its own pitch-search geometry, Hanning crossfade table, and paged input and output design. It adds a paged input ring with direct feed from the decoder ring, a unified pyramid search for rates at or above 22.05 kHz with a low-rate ladder below, and an ESP-ADF audio-element wrapper plus a field-mapped migration path from `audio_sonic`. See the [architecture note](docs/architecture.md#flat-build-shape-and-units) and [NOTICE](NOTICE) for the upstream attribution.

### What are the processing stages from input to output?

The pipeline runs input pages through rate-dependent decimation and pitch search, applies the speed change with the crossfade and synthesis kernel, and queues output in fixed pages for the sink. The stages are input pages and direct feed, decimation, pitch search, synthesis and OLA, and output pages with backpressure; the [architecture note](docs/architecture.md) walks each stage.

### How do paged input and direct feed address the embedded pipeline constraints?

Paged input replaces one contiguous growable buffer with fixed-size pages linked into a ring, and the element reads the decoder ring straight into free page space with no staging copy. Fixed blocks bound memory use, recycled pages avoid heap fragmentation, and capacity is frozen at open from the search window plus reserve pages. See [Paged input and direct feed](docs/architecture.md#paged-input-and-direct-feed) and the [component README](components/pyramidic/README.md#buffering-policy).

### How does the decimation stage work?

Above 22.05 kHz the search uses eager box-mean and three-frame rings updated once per input frame; below 22.05 kHz a low-rate ladder decimates by 2, 3, or 4 depending on rate, with a full-rate search under 8 kHz. Persistent rings keep decimation continuous without re-decimating overlapping windows; the low-rate ladder's (inputs below 22.05 kHz) half-rate middle stage is lazy and builds only the samples its window needs. See [Pitch search](docs/architecture.md#pitch-search).

### How does the pitch-search stage work?

Pitch search is coarse-to-fine: a coarse level compares C-frame box means over a wide lag range, a middle level searches the three-frame ring of the skip=3 decimated buffer (same global decimation grid) around the coarse winner with a masked AMDF, and a fine level resolves the raw-audio period by at most two samples per side. For rates at or above 22.05 kHz the geometry is the unified pyramid with coarse skip `C = 3*floor(F/11025)`; below that is the low-rate ladder. See [Pitch search](docs/architecture.md#pitch-search).

### How does the synthesis/OLA stage work?

Synthesis joins periods at detected pitch boundaries with a Hann-weighted crossfade; the advance through input is snapped to a fixed synthesis grid so search and synthesis agree on period boundaries without re-decimating. Speeds between 0.5x and 2.0x combine overlap-add events with copy steps, and fixed-point ratio remainders and grid residues keep output length from drifting. At extreme speeds a zero-guard advances one period with no output instead of dividing by zero. See [Crossfade and grid alignment](docs/architecture.md#crossfade-and-grid-alignment).

### How do output pages and backpressure work?

Output is a first-in, first-out queue of fixed-size pages; one page is allocated at open, the queue grows on demand, and consumed pages recycle through a free list. A single emit stays within one page, and at end of input flush feeds silence through the DSP to push the real tail out, then truncates the output to the expected length. The output budget bounds each process pass so the element drains before the next pass; nothing is dropped when the consumer lags. See [Output pages and backpressure](docs/architecture.md#output-pages-and-backpressure).

### What is compact vs non-compact scheduling?

Non-compact and compact are two scheduling forms that produce the same output; compact caps synthesis work per pass and can pause mid-crossfade so memory and work held between a process and drain pass stay bounded at high sample rates. The automatic rule uses compact for stereo above 48 kHz and non-compact elsewhere; compile-time overrides exist for integration experiments, but the shipped build exposes no user-facing choice. See [Scheduling](docs/architecture.md#scheduling).

### Why no pitch shifting, resampling, or chord pitch?

v1 is built around audio speed-up, the most widely consumed scenario, and stays a pure time-stretcher: pitch shifting, resampling, and chord pitch are not implemented. The controls are accepted for ESP-ADF compatibility and reported as unsupported, with pitch clamped to 1.0; see the [component README](components/pyramidic/README.md#v1-limits) and [Limits and non-goals](docs/architecture.md#limits-and-non-goals).

### Why only mono and stereo?

The element and core are validated for one or two channels; streams with other channel counts return an error (the PC `pyramidicCreateStream` returns `NULL`), and more than two channels is out of scope in v1. See [Limits and non-goals](docs/architecture.md#limits-and-non-goals) and the [PC README](pc/README.md#library).

### Does it need PSRAM?

No: the page rings and working buffers are sized in internal SRAM and bounded by the search window and page geometry, not by audio length. That is a design fact rather than a hardware guarantee; see the [Memory model](docs/architecture.md#memory-model).

### What is the DIO/QIO trade-off, and how do I choose?

QIO is the shipped default flash read mode on all five supported targets (ESP32, ESP32-S2, ESP32-S3, ESP32-C3, ESP32-C6). DIO remains a compatibility option, but it is not the shipped default. See the [micro-app README](examples/microapp/README.md) and [claims](docs/claims.md).

### How are throughput and time accuracy measured and claimed?

Throughput is reported as total system speed — the achieved `full_rtf` of a full-playback run, alongside the asked speed as context — and is strongly dependent on the decoder and source media; every row carries its board, chip, CPU frequency, I-cache, flash mode, and release configuration. Time accuracy is a PC-only comparison of delivered output length with expected length. No number is published until its method completes and a row carries evidence; the two claim classes are kept separate and neither is evidence for the other. See [claims.md](docs/claims.md).

### Why is there no support contract or roadmap?

Pyramidic is a personal project: feedback and bug reports are welcome through the [issue tracker](https://github.com/MaxK-Pyramidic/pyramidic/issues), but there is no support contract, response-time promise, or roadmap commitment. See [Questions and feedback](README.md#questions-and-feedback) and the [non-claims](docs/claims.md#non-claims).

### Why is the speed cap 64x?

The 64x cap is a safety backstop above the real operating ceiling, not a claim about what any board reaches; it leaves headroom for faster boards and keeps the search from being bound by the app. The integer crossfade remains well inside its safe range at 64x, and at extreme speeds the zero-guard can return a short or empty stream by design instead of crashing. See [Limits and non-goals](docs/architecture.md#limits-and-non-goals) and the [component README](components/pyramidic/README.md#v1-limits).

### Why does throughput depend on I-cache placement, and how is it handled in the shipped build?

Throughput rows carry the I-cache size because instruction fetch is part of total system speed: the same decoder and stretcher on a board with a different I-cache, or with different hot-code placement, will not reach the same achieved speed. The shipped default places the hot Opus codec objects (`entdec`, `mathops`, `kiss_fft`, and the Xtensa `dsps_dotprod_s16_ae32` leaf where present) in IRAM on every supported target; the micro-app exposes one switch, `MICROAPP_OPUS_HOT_IRAM` (default on), to turn that placement off and free IRAM. Placement changes where code runs from, never the output; the published claims use the default on configuration and off is not a measured throughput configuration. The boot fingerprint reports `OPUS_IRAM=1/0`. See [claims](docs/claims.md) for the row configuration and the [micro-app README](examples/microapp/README.md) for the reported `icache_kb` field.

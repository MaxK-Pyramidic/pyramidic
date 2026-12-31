# Pyramidic PC library and CLI

Copyright (c) 2026 ***MaxK***. Licensed under Apache-2.0 (see the root `LICENSE` and `NOTICE`).

`Pyramidic` is a time-stretcher: it changes playback speed without changing pitch.
This directory builds the PC library and CLI: `libpyramidic` and the `pyramidic`
WAV converter. Pitch shifting, resampling, and chord pitch are not part of v1.

## Build

```sh
cd pc
make
```

This produces:

| artifact | purpose |
|---|---|
| `pyramidic` | command-line WAV converter |
| `libpyramidic.a` | static library |
| `libpyramidic.so.1.0.0` | shared library (soname `libpyramidic.so.1`, with `libpyramidic.so.1` and `libpyramidic.so` symlinks) |

The default architecture flag is `-march=native`. For a portable build:

```sh
make clean && make MARCH=-march=x86-64-v2
```

The build compiles the flat core as separate units: entry, pitch (entry,
pyramid, refine, generic), decimation, orchestrator, OLA, state, input/output
pages, flush, allocation, and the Hanning LUT. With GCC, the CLI and shared
library link under LTO (`LTO ?= -flto`); with Clang, `LTO` defaults empty and
GCC-only alignment flags are skipped so `make CC=clang check` builds cleanly.
The static archive is built from separate non-LTO copies of the same sources
so any compatible toolchain can link it, and the shared library exports only
the 19 public `pyramidic.h` symbols via `libpyramidic.map`. `AR` and `RANLIB`
default to `ar` and `ranlib` and can be overridden on the command line. No form
selector.

## Install

```sh
make install                 # PREFIX=/usr/local by default
make install PREFIX=$HOME/.local
make install DESTDIR=/path/to/staging
make uninstall
```

Installed: `bin/pyramidic`, `include/pyramidic.h`, `include/pyramidic_internal.h`,
`lib/libpyramidic.a`, `lib/libpyramidic.so.1.0.0` plus symlinks. `pyramidic.h`
is standalone (does not include `pyramidic_internal.h`); the internal header
serves legacy and element consumers. The static archive is portable (non-LTO
objects).

## CLI

```sh
./pyramidic -s 1.5 input.wav output.wav
```

| option | meaning |
|---|---|
| `-s speed` | speed factor; `1.5` means 1.5× faster |
| `-p pitch` | pitch factor; clamped to 1.0 in v1 (time-stretching only) |
| `-v volume` | volume scale factor |
| `-c`, `-o`, `-q`, `-r` | not supported in v1; reported and ignored |

Input must be 16-bit PCM WAV, mono or stereo. Speed is clamped to the range
0.1–64.0.

## Library

The public header is `pyramidic.h` (requires C99 or C++11+ for the `static inline`
float bridges; defines `PYRAMIDIC_VERSION`). Include it and link with `-lpyramidic`:

```c
#include "pyramidic.h"

pyramidicStream stream = pyramidicCreateStream(44100, 1);
if (stream == NULL) {
  /* allocation failure */
}
pyramidicSetSpeed(stream, 1.5f);
pyramidicWriteShortToStream(stream, samples, numSamples);
int available = pyramidicSamplesAvailable(stream);
int written = pyramidicReadShortFromStream(stream, out, maxSamples);
pyramidicFlushStream(stream);
pyramidicDestroyStream(stream);
```

The full v1 surface is: `pyramidicCreateStream`, `pyramidicDestroyStream`,
`pyramidicWriteShortToStream`, `pyramidicReadShortFromStream`, `pyramidicFlushStream`,
`pyramidicSamplesAvailable`, `pyramidicInputCapacity`, `pyramidicInputBacklog`,
`pyramidicFeedShortToStream`, `pyramidicProcessStream`,
`pyramidicGetSpeedQ15`, `pyramidicSetSpeedQ15`, `pyramidicGetPitchQ8`,
`pyramidicSetPitchQ8`, `pyramidicGetVolumeQ15`, `pyramidicSetVolumeQ15`,
`pyramidicSetQuality`, `pyramidicGetMinSpeed`, `pyramidicGetMaxSpeed`, plus the
float bridges `pyramidicGetSpeed`, `pyramidicSetSpeed`, `pyramidicGetPitch`,
`pyramidicSetPitch`, `pyramidicGetVolume`, `pyramidicSetVolume`.

`pyramidicSetQuality` is a documented no-op in v1. `pyramidicSetPitch` accepts a
factor but clamps it to 1.0. Streams are mono (1 channel) or stereo (2 channels);
other channel counts return `NULL` from `pyramidicCreateStream`.
`pyramidicInputCapacity` returns logical input queue capacity in frames and
`pyramidicInputBacklog` the queued frames, so manual feed/process callers can
bound each feed to their difference.

A consumer linking the static archive gets the whole Pyramidic pipeline; no special linker flags.

## Check

```sh
make check
```

The check runs 0.5×, 1.5×, and 3.0× against the golden MD5s, then the boundary
cases (`-s 4.0`, `-s 1.5 -p 1.2`) for crash-freedom. Golden hashes, input hash,
and build flags: [`../assets/goldens.md`](../assets/goldens.md).

## Links

[Root README](../README.md) · [Goldens](../assets/goldens.md) · [FAQ](../FAQ.md)

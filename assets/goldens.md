# PC check goldens

Copyright (c) 2026 ***MaxK***.

Expected MD5s for the `pyramidic` PC CLI at the three speeds exercised by `make check`
in `pc/`. The shipped build uses one fixed pitch-search configuration with no
build-time form selector or menu.

**Input:** `talking.wav` (44.1 kHz, 16-bit mono), SHA-256
`26c3ceacfb31a7300824a3841904f077856bdba41dafba0310c603cabb86d07f`.

### Sealed goldens

| command (run from `pc/`) | MD5 |
|---|---|
| `./pyramidic -s 0.5 ../assets/talking.wav out.wav` | `75f7dfd98ff7202431d0ffdb01ad2451` |
| `./pyramidic -s 1.5 ../assets/talking.wav out.wav` | `a056ee8b0fe9757f16cc49903e8847c9` |
| `./pyramidic -s 3.0 ../assets/talking.wav out.wav` | `d17df6cbb4c3eee034d262e8dc3c4479` |

**Boundary runs (crash-only, no MD5 expected):**

| command | expectation |
|---|---|
| `./pyramidic -s 4.0 ../assets/talking.wav out.wav` | completes without a crash |
| `./pyramidic -s 1.5 -p 1.2 ../assets/talking.wav out.wav` | completes without a crash; pitch clamps to 1.0 (the clamp note goes to stderr) |

**Build flags:** `-O3 -flto -ffast-math`, alignment flags, no search defines
(the pitch-search configuration is fixed in the core), and `MARCH` (default
`-march=native`; override with `make MARCH=-march=x86-64-v2`). `make check`
compares the sealed MD5s automatically.

**Portability:** the MD5s are identical under `-march=x86-64-v2` and
`-march=native`, so the literals are portable within x86-64.

[PC README](../pc/README.md)

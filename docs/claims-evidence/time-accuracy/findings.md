# Time-accuracy measurements (Pyramidic 1.0.0 vs upstream Sonic)

- **Date:** 2026-12-29. PC-only, machine-only. No listening, no subjective pairs.
- **Method:** Synthetic 120 s 30 fps marker video paired with a 50 ms 1 kHz click every 5 s (24 markers); both engines were built on PC (`Pyramidic` 1.0.0 with `make check` passing vs a `-O2` build from pinned upstream Sonic commit `b93885d`) and run at 1.5x, 2.0x, 2.5x, and 3.0x; muxed without `-shortest`; flash/click detection self-tested (24/24/24, 0.023 ms offsets). Real-content length check ran on a 44.1 kHz stereo speech excerpt resampled with SoX.
- **Rows:** `marker-report.csv` 24, `rate-report.csv` 48, `rate-length-check.csv` 56 — all `ok`.

## Numbers (worst case across each file)

| File | Engine | Worst final offset | Worst drift | Worst length error |
|---|---|---:|---:|---:|
| marker (initial) | ours | +0.771 ms | -0.929 ms/min | -0.068 ms |
| marker (initial) | ref | -689.750 ms | -899.209 ms/min | -723.000 ms |
| rate extension | ours | +0.750 ms | -0.929 ms/min | -0.079 ms |
| rate extension | ref | -690.250 ms | -899.949 ms/min | -725.000 ms |
| length (real) | ours | — | — | -0.125 ms |
| length (real) | ref | — | — | -181.625 ms |

## Classification

- **Pyramidic: no visible desync at 1.5–3.0x.** Worst length error magnitude is 0.125 ms over all tested rates and speeds (exact within a few samples); worst marker final offset magnitude is 0.771 ms.
- **Reference-only drift above 2x** (worst -725 ms at 8 kHz 2.5x). Recorded, never substituted.
- Descriptive only; not a guarantee for all content.

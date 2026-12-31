# Audio rights and provenance (non-infringement memo)

**Scope:** every audio file in `assets/` and every committed C-array header under
`examples/microapp/main/media/` that the micro-app can play.

**Explicit claim — no infringement.** We claim no third-party copyright infringement for the
**16 published flavours** listed in §5. Every one is either:

- a sample from Bill Cox's Apache-2.0 `sonic` repository whose own samples README states that all
  sound samples are in the public domain, or
- derived solely from a LibriVox recording that LibriVox publishes as public domain in the USA, whose
  source text is public domain in the USA and the EU, and whose reader donated the recording to the
  public domain under LibriVox's stated policy.

No commercial music, no third-party copyrighted recording, and no other third-party content is
included. The modifications we make (trim, resample, re-encode) are permitted for public-domain
material; LibriVox states that its recordings may be used "however we wish", including modification
and sale.

**No other audio is shipped.** The micro-app carries only the 16 published flavours documented
below; the only other audio files in `assets/` are the upstream PCM input and its 22.05 kHz
derivative, and the LibriVox excerpt master, all described in §1–§3.

---

## 1. Source A — Bill Cox's Sonic samples

- Upstream: `https://github.com/waywardgeek/sonic`, commit
  `b93885dcb70aae50c6f76b0fe4e0868f029a077e`, Apache License 2.0.
- Files used: `talking.wav` (the PC-side input and every `talking_*` asset) and
  `talking_22k05_mono.wav` (a 22.05 kHz PCM PC sample, unified PYRAMID path; resampled from
  `talking.wav` to 22.05 kHz mono). Neither is a micro-app flavour.
- Upstream statement (quoted from the repository's `samples/README`): **"All sound samples are in
  the public domain."**
- Hashes: `talking.wav` `26c3ceacfb31a7300824a3841904f077856bdba41dafba0310c603cabb86d07f`;
  `talking_22k05_mono.wav` `1b7ad99fbb2e28075522683b421bd75cb77cc7ac049cdcb0c91055bb11d73b02`.
- The derived `talking_*` assets are resampled and re-encoded from `talking.wav`; public-domain
  material may be modified and redistributed. No credit is legally required; upstream is credited as
  courtesy in `NOTICE`.

## 2. Source B — LibriVox recording

- Book: *The Seven Wonders of the Ancient World*, Edgar James Banks, 1916.
- Section used: **I — "The Pyramid of Khufu"**, reader **THBosc** (LibriVox reader 11399), total
  duration 46:09; catalog date 2017-04-12.
- Catalog: `https://librivox.org/seven-wonders-ancient-world-by-edgar-james-banks/`
- Archive item: `https://archive.org/details/seven_wonders_ancient_world_1704_librivox`
  - Verified Archive.org metadata (`20261230`): Publication date `2017-04-12`;
    Usage **`Public Domain Mark 1.0`** (`http://creativecommons.org/publicdomain/mark/1.0/`);
    Item Size `831.9M` (note: `Public Domain Mark 1.0`, not `CC0 1.0 Universal`).
- Master file used (the original VBR upload, **not** the 128 kb derivative):
  `https://www.archive.org/download/seven_wonders_ancient_world_1704_librivox/sevenwonders_01_banks.mp3`
  — 47,444,992 bytes, SHA-256
  `097150b1f600d675bbb612f8a62048ff2e85726d0d177269d5a76fa4263509db`, acquired 20261123 - 0918.
- Chosen span: **00:01:00–00:02:30** (90.000 s), after the LibriVox disclaimer. The published
  excerpt is `speech_long_source.flac` (44.1 kHz mono FLAC, 3,191,714 bytes, SHA-256
  `833e07b88855ba8bae3749307a72dbc26e2c712f3c104c3225d2671959d53be6`).

### Public-domain basis

- Catalog banner (quoted): **"LibriVox recordings are Public Domain in the USA. If you are not in the
  USA, please verify the copyright status of these works in your own country before downloading,
  otherwise you may be violating copyright laws."**
- LibriVox public-domain page (quoted, `https://librivox.org/pages/public-domain/`): **"all our
  recordings are public domain (definitely in the USA…)"**; **"if you record for LibriVox, all your
  recordings will be donated to the public domain"**; **"you may do whatever you like with our
  recordings – you don't need permission"**.
- Source text: published **1916**, public domain in the USA (published before 1929). Edgar James
  Banks died **1945**; life+70 expired in **2016**, so the text is public domain in the EU as well.
- Recording: the volunteer reader donated the recording to the public domain under the LibriVox
  policy quoted above.

### Residual (stated, not hidden)

LibriVox's public-domain statement is **US-centric**; it does not warrant worldwide public-domain
status of the recording. Our claim is therefore: the recording is public domain in the USA under
LibriVox's published policy and the source text is public domain in the USA and the EU. If formal
worldwide certainty is ever required, replace this source with a CC0 recording (e.g. a CC0 WAV from
Freesound/Commons) and re-cut the assets in a new plan.

### European Union legal notes

This section summarizes the practical status in the EU/EEA/UK/Switzerland (informational, not
formal legal advice):

- **Underlying book text (clear across Europe):** *The Seven Wonders of the Ancient World*
  (Edgar James Banks, published 1916, author died 1945) entered the public domain under EU
  Directive 2006/116/EC (`life + 70` years) at the end of 2015. The common "US-only public domain
  book" trap does not apply to this text.
- **Recording neighbouring rights (formal paper gap disclosed):** Under EU Directive 2011/77/EU,
  performer and phonogram producer neighbouring rights run 70 years from lawful publication
  (through 2087 for a 2017 recording). The Archive.org item carries **Public Domain Mark 1.0**,
  which is a status label rather than **CC0 1.0 Universal** and does not include CC0's formal
  Tier-2 fallback license. Civil-law jurisdictions such as Germany (*UrhG* §§ 73, 85) and France
  (*CPI*) generally do not recognize pure abandonment of economic rights, so EU redistribution of
  the 90 s excerpt relies on volunteer reader **THBosc**'s donation under LibriVox's published
  permission (*"you may do whatever you like with our recordings – you don't need permission"*).
- **Moral rights (Germany/France):** Inalienable moral rights (attribution and integrity) cannot be
  waived even under CC0. Reader **THBosc** (LibriVox reader 11399) is credited here and in
  `NOTICE`, and the 90 s excerpt is used solely as a neutral technical speech benchmark.
- **Core and PC library decoupling:** `components/pyramidic/` and `pc/` contain **zero** LibriVox
  material (`make -C pc check` uses only Bill Cox's `talking.wav`). Downstream users who prefer not
  to redistribute LibriVox demo media can vendor `components/pyramidic/` or `pc/` directly without
  the nine `*_long_*` example flavours in `examples/microapp/`.

## 3. Chain of custody

1. URL → downloaded master MP3 (hash above).
2. Master MP3 → `speech_long.wav` (90.000 s, 44.1 kHz mono PCM):
   `ffmpeg -ss 00:01:00 -t 90 -i sevenwonders_01_banks.mp3 -ac 1 -ar 44100 -c:a pcm_s16le speech_long.wav`
3. `speech_long.wav` → published excerpt `speech_long_source.flac`:
   `ffmpeg -i speech_long.wav -c:a flac -compression_level 8 speech_long_source.flac`
4. Excerpt → each derived asset (commands in §4). The intermediate WAV is not shipped.

A verifier can re-run steps 2–4 and compare the asset hashes in §5.

## 4. Exact derivative commands

```bash
# 22.05 kHz mono PCM sample from the short source
sox talking.wav -r 22050 -c 1 talking_22k05_mono.wav

# Opus long — 48 kHz, 48 kbps, default application (Hybrid), 20 ms, VBR
sox speech_long.wav -r 48000 -c 1 tmp_long_48k_mono.wav
sox speech_long.wav -r 48000 -c 2 tmp_long_48k_stereo.wav
ffmpeg -i tmp_long_48k_mono.wav   -c:a libopus -b:a 48k -ar 48000 -ac 1 -frame_duration 20 speech_long_48k_mono.opus
ffmpeg -i tmp_long_48k_stereo.wav -c:a libopus -b:a 48k -ar 48000 -ac 2 -frame_duration 20 speech_long_48k_stereo.opus
# Opus short — 48 kHz, 48 kbps, default application (Hybrid), 20 ms, VBR (dual-mono)
sox talking.wav -r 48000 -c 2 tmp_48k_stereo.wav
ffmpeg -i tmp_48k_stereo.wav -c:a libopus -b:a 48k -ar 48000 -ac 2 -frame_duration 20 talking_48k_stereo.opus

# AAC long — AAC-LC ADTS, 128 kbps target, native rate
for r in 8000 16000 22050 44100 88200 96000; do
  case $r in 8000) n=8k;; 16000) n=16k;; 22050) n=22k05;; 44100) n=44k1;; 88200) n=88k2;; 96000) n=96k;; esac
  sox speech_long.wav -r $r -c 2 tmp_long_${n}_stereo.wav
  ffmpeg -i tmp_long_${n}_stereo.wav -c:a aac -b:a 128k -ar $r -ac 2 -f adts speech_long_${n}_stereo.aac
done
ffmpeg -i speech_long.wav -c:a aac -b:a 128k -ar 44100 -ac 1 -f adts speech_long_44k1_mono.aac

# Short stereo — AAC-LC ADTS, 128 kbps target, native rate
sox talking.wav -r 8000  -c 2 tmp_8k_stereo.wav
sox talking.wav -r 16000 -c 2 tmp_16k_stereo.wav
sox talking.wav -r 22050 -c 2 tmp_22k05_stereo.wav
sox talking.wav -r 44100 -c 2 tmp_44k1_stereo.wav
sox talking.wav -r 88200 -c 2 tmp_88k2_stereo.wav
sox talking.wav -r 96000 -c 2 tmp_96k_stereo.wav
ffmpeg -i tmp_8k_stereo.wav    -c:a aac -b:a 128k -ar 8000  -ac 2 -f adts talking_8k_stereo.aac
ffmpeg -i tmp_16k_stereo.wav   -c:a aac -b:a 128k -ar 16000 -ac 2 -f adts talking_16k_stereo.aac
ffmpeg -i tmp_22k05_stereo.wav -c:a aac -b:a 128k -ar 22050 -ac 2 -f adts talking_22k05_stereo.aac
ffmpeg -i tmp_44k1_stereo.wav  -c:a aac -b:a 128k -ar 44100 -ac 2 -f adts talking_44k1_stereo.aac
ffmpeg -i tmp_88k2_stereo.wav  -c:a aac -b:a 128k -ar 88200 -ac 2 -f adts talking_88k2_stereo.aac
ffmpeg -i tmp_96k_stereo.wav   -c:a aac -b:a 128k -ar 96000 -ac 2 -f adts talking_96k_stereo.aac
```

## 5. Asset map (16 flavours)

| # | flavour | asset | source | rate / ch | duration | bytes | SHA-256 |
|---:|---|---|---|---|---:|---:|---|
| 1 | `opus_48k_stereo` | `talking_48k_stereo.opus` | Bill Cox | 48000 / 2 | 23.19 s | 139,872 | `f8100c7f37437e8ea8516ca61139b5c50ed641fb3ddceb4331485ace29e61137` |
| 2 | `opus_long_48k_stereo` | `speech_long_48k_stereo.opus` | LibriVox | 48000 / 2 | 90.007 s | 513,683 | `dfc57c58bb0aebf68ca25a07051bed965bfe78b352c7cf05f91e7e3bd65f63d6` |
| 3 | `opus_long_48k_mono` | `speech_long_48k_mono.opus` | LibriVox | 48000 / 1 | 90.007 s | 519,764 | `d363aa30114f2cdac73883b0b2a6629cb55143501b5b71db28291b9ff1a90025` |
| 4 | `aac_8k_stereo` | `talking_8k_stereo.aac` | Bill Cox | 8000 / 2 | 23.424 s | 131,616 | `6988cb34f23f10b0818de4b26f320cb9bcc7d148a597aeeae1d9e9d274027e55` |
| 5 | `aac_16k_stereo` | `talking_16k_stereo.aac` | Bill Cox | 16000 / 2 | 23.296 s | 260,800 | `026db0764aaa2ae9d4f9c944bd47c87a3c111d8ce3ad7490343f06a2478f48a3` |
| 6 | `aac_22k05_stereo` | `talking_22k05_stereo.aac` | Bill Cox | 22050 / 2 | 23.266 s | 340,806 | `d0f346fad810be04f835e6514bca09928547ce4f756db4eb3c9631aed0d3b843` |
| 7 | `aac_44k1_stereo` | `talking_44k1_stereo.aac` | Bill Cox | 44100 / 2 | 23.220 s | 377,287 | `499f8abec41d68b6ce89639a80a835fc9d61e8ddb051473df735f0593090f884` |
| 8 | `aac_88k2_stereo` | `talking_88k2_stereo.aac` | Bill Cox | 88200 / 2 | 23.208 s | 385,494 | `dc6d06486bc00b8e39cc9db568bc96751bd77a7ffd233401462d505945bcbe41` |
| 9 | `aac_96k_stereo` | `talking_96k_stereo.aac` | Bill Cox | 96000 / 2 | 23.211 s | 387,338 | `08f02f01cfd5b4d82a964fadf17d3c7f1d133ab08104aad0da95e0d0ee782edf` |
| 10 | `aac_long_8k_stereo` | `speech_long_8k_stereo.aac` | LibriVox | 8000 / 2 | 90.240 s | 573,718 | `bc1eeda48ef83e7239fd46288bae92516461270f2a945f8e02188666b0b4b604` |
| 11 | `aac_long_16k_stereo` | `speech_long_16k_stereo.aac` | LibriVox | 16000 / 2 | 90.112 s | 1,091,939 | `98d186f5ce75fcfcedf609594ee99c163b60983a08bad87c48e864e751c7bd68` |
| 12 | `aac_long_22k05_stereo` | `speech_long_22k05_stereo.aac` | LibriVox | 22050 / 2 | 90.047 s | 1,433,750 | `1cb44262968766d7da521c5fbd0687230678e61f3391162cc51d94ab118922a3` |
| 13 | `aac_long_44k1_stereo` | `speech_long_44k1_stereo.aac` | LibriVox | 44100 / 2 | 90.024 s | 1,462,591 | `f6ae0b2403c512599978ec49fea78eb7a8658c38a6957cdd7515cb6ce05f2c86` |
| 14 | `aac_long_88k2_stereo` | `speech_long_88k2_stereo.aac` | LibriVox | 88200 / 2 | 90.012 s | 1,497,838 | `11dd7b25e6af9041d47e1412b3d729670aacb0a07dad772a14869371529363b3` |
| 15 | `aac_long_96k_stereo` | `speech_long_96k_stereo.aac` | LibriVox | 96000 / 2 | 90.016 s | 1,509,516 | `2ac210712505f5e8efc47cfd40e80e3f3eb3cef39772a66ee3624310f75e68a1` |
| 16 | `aac_long_44k1_mono` | `speech_long_44k1_mono.aac` | LibriVox | 44100 / 1 | 90.024 s | 1,573,916 | `e2a2fb994391582a41062abf2f4cf477a17579e6475a8d2adc81e9b3a25b901f` |

Notes: AAC actual bitrates are encoder-capped below the 128 kbps target at low rates; per-asset
actuals are in `assets/README.md`. The Opus long files are Hybrid (TOC config 12–15) for every
packet: mono 4501/4501 config 15; stereo 4470 config 15 + 31 config 13.

## 6. How to verify

```bash
cd assets
awk -F'|' '/^\| [0-9]+ \|/ {gsub(/[ `]/,"",$4); gsub(/[ `]/,"",$9); print $9"  "$4}' RIGHTS.md | sha256sum -c -
```

Decode-back (never trust the ADTS container duration):

```bash
ffmpeg -v error -i speech_long_96k_stereo.aac -f s16le -acodec pcm_s16le - | wc -c
# samples = bytes / 2 / channels; seconds = samples / rate
```

Opus TOC gate: every audio packet's first byte `>> 3` must be 12–15 (Hybrid). AAC gate: every ADTS
header must carry the stated sampling-frequency index (8k=11, 16k=8, 22.05k=7, 44.1k=4, 88.2k=1,
96k=0) and the stated channel configuration.

## 7. Change log

- **20261123** — memo created for the published grid. Section I (male, THBosc) replaces the
  drafted section II (female, Linda Johnson); 90 s span from the original VBR upload; lossless FLAC
  excerpt published.
- **20261127** — memo finalized for the published 16-flavour grid; only the published assets are
  shipped.
- **20261230** — recorded verified Archive.org Usage metadata (`Public Domain Mark 1.0`,
  `2017-04-12`, `831.9M`) and added European Union legal notes (underlying text PD since 2016,
  Dir. 2011/77/EU neighbouring-rights nuance vs CC0 1.0, moral-rights attribution for THBosc, and
  core/PC decoupling).

# Assets — provenance, licences, and the build recipe

Every file here is either **upstream's own public-domain sample**, a **public-domain LibriVox
recording**, or **derived from one** by a recorded, reproducible command. Nothing else ships. The
explicit, traceable non-infringement memo is [`RIGHTS.md`](./RIGHTS.md); this README is the working
inventory and recipe.

Size note: the media files here are about 18 MB; their committed C-array headers under
`examples/microapp/main/media/` are about 75 MB (one header per published flavour; only the selected
one is compiled into a build).

## Licence facts (why these are safe)

- The upstream project is **Bill Cox's `sonic`** — *Simple library to speed up or slow down
  **speech*** — **Apache 2.0** (`waywardgeek/sonic` @ `b93885dcb70aae50c6f76b0fe4e0868f029a077e`).
  Its `samples/README` states: *"These wav files show how Sonic performs at increasing speech
  rates. **All sound samples are in the public domain.**"*
- The long source is a **LibriVox** recording: *The Seven Wonders of the Ancient World*, Edgar James
  Banks, 1916, section I "The Pyramid of Khufu", reader **THBosc**. LibriVox publishes its
  recordings as public domain in the USA and states that readers donate them to the public domain;
  the source text (1916; author died 1945) is public domain in the USA and the EU. See `RIGHTS.md`
  for the quoted statements, URLs, hashes, and the stated US-centric residual.
- **Public-domain material may be modified and redistributed** (including resampling and
  re-encoding) — that is what makes the 48 kHz / 88.2 kHz / 96 kHz flavours possible at all.
- Every derived file in this folder comes from `talking.wav` or the LibriVox excerpt; no
  third-party recording is shipped, and the folder holds only the published media.

## The files

Every Opus asset is **48 kbps default application** (Hybrid: every packet TOC config 12–15). Every
AAC asset targets **128 kbps LC ADTS**; the encoder caps below that at low rates, so each asset's
measured actual bitrate is listed in the table below. The long assets are 90 s; the short assets
are about 23 s.

**Naming rule:** every asset ends in an explicit `_mono` or `_stereo` channel suffix, last in
the stem before the extension. Long-source assets are `speech_long_*`; short-source assets are
`talking_*`. The upstream PCM file (`talking.wav`) keeps its upstream name unchanged; it is mono.

| file | codec / bitrate | rate carried | decoded length | role |
|---|---|---|---|---|
| `talking.wav` | PCM 16-bit mono | **44,100 Hz** | 23.19 s | upstream's human-speech sample — the PC-side input and the upstream-parity reference |
| `talking_22k05_mono.wav` | PCM 16-bit mono | **22,050 Hz** | 23.19 s | `talking.wav` resampled to 22.05 kHz — a 22.05 kHz PCM PC sample (unified PYRAMID path, k=2, C=6) |
| `speech_long_source.flac` | FLAC 16-bit mono | **44,100 Hz** | 90.00 s | published excerpt of the LibriVox source (00:01:00–00:02:30); provenance master, not played |
| `talking_48k_stereo.opus` | Opus 48 kbps stereo Hybrid | 48,000 Hz | 23.19 s | micro-app flavour **Opus-48k stereo** (default; dual-mono from `talking.wav`) |
| `speech_long_48k_stereo.opus` | Opus 48 kbps stereo Hybrid | 48,000 Hz | 90.01 s | micro-app flavour **Opus-long 48k stereo** (dual-mono from the LibriVox excerpt) |
| `speech_long_48k_mono.opus` | Opus 48 kbps mono Hybrid | 48,000 Hz | 90.01 s | micro-app flavour **Opus-long 48k mono** |
| `talking_8k_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (45.0 kbps actual) | **8,000 Hz** | 23.42 s | micro-app flavour **AAC-8k stereo** — true 8 kHz decode, PYR2 path |
| `talking_16k_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (89.6 kbps actual) | **16,000 Hz** | 23.30 s | micro-app flavour **AAC-16k stereo** — true 16 kHz decode |
| `talking_22k05_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (117.2 kbps actual) | **22,050 Hz** | 23.27 s | micro-app flavour **AAC-22.05k stereo** |
| `talking_44k1_stereo.aac` | **raw ADTS** AAC 128 kbps LC stereo (130.0 kbps actual) | 44,100 Hz | 23.22 s | micro-app flavour **AAC-44.1k stereo** (pyramid-path AAC) |
| `talking_88k2_stereo.aac` | **raw ADTS** AAC 128 kbps stereo (132.9 kbps actual) | 88,200 Hz | 23.21 s | micro-app flavour **AAC-88.2k stereo** — the 88.2 kHz AAC case (unified PYRAMID, C=24) |
| `talking_96k_stereo.aac` | **raw ADTS** AAC 128 kbps stereo (133.5 kbps actual) | 96,000 Hz | 23.21 s | micro-app flavour **AAC-96k stereo** — the 96 kHz upper-envelope AAC case |
| `speech_long_8k_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (50.9 kbps actual) | **8,000 Hz** | 90.24 s | micro-app flavour **AAC-long 8k stereo** |
| `speech_long_16k_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (96.9 kbps actual) | **16,000 Hz** | 90.11 s | micro-app flavour **AAC-long 16k stereo** |
| `speech_long_22k05_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (127.4 kbps actual) | **22,050 Hz** | 90.05 s | micro-app flavour **AAC-long 22.05k stereo** |
| `speech_long_44k1_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (130.0 kbps actual) | 44,100 Hz | 90.02 s | micro-app flavour **AAC-long 44.1k stereo** |
| `speech_long_88k2_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (133.1 kbps actual) | 88,200 Hz | 90.01 s | micro-app flavour **AAC-long 88.2k stereo** |
| `speech_long_96k_stereo.aac` | **raw ADTS** AAC 128 kbps target stereo (134.2 kbps actual) | 96,000 Hz | 90.02 s | micro-app flavour **AAC-long 96k stereo** |
| `speech_long_44k1_mono.aac` | **raw ADTS** AAC 128 kbps target mono (139.9 kbps actual) | 44,100 Hz | 90.02 s | micro-app flavour **AAC-long 44.1k mono** (mono demo) |

**Why raw ADTS and not MP4/`.m4a`:** the ESP-ADF `aac_decoder` does include an m4a demuxer, but
m4a parsing is inherently vulnerable on MCUs with their limited RAM. Raw **ADTS** is used to
avoid possible problems with long m4a files. (ADTS also puts the sampling-frequency index in
*every* frame header.)

**Why 8 kHz and 16 kHz are AAC, not Opus:** AAC-LC carries both natively, and the ADF AAC decoder
outputs the stream's native rate (the 8 kHz pair decodes at 8000 Hz and takes the low-rate DSP
path). The ADF Opus decoder outputs 48 kHz here; OpusHead's "input-rate" is advisory. **Why Opus
cannot carry 96 kHz:** the Opus format caps at 48 kHz, and libopus's *encoder* accepts only
8/12/16/24/48 k — so **96 kHz and 88.2 kHz are AAC-only**.

## Build recipe (exactly what produced the derived files)

```bash
# 1. Bill Cox's public-domain source (or use the copy in this folder)
curl -sLO https://raw.githubusercontent.com/waywardgeek/sonic/master/samples/talking.wav
# short 22.05 kHz mono PCM sample (unified PYRAMID path)
sox talking.wav -r 22050 -c 1 talking_22k05_mono.wav

# 2. LibriVox source: original VBR upload of section I (not the 128 kb derivative)
curl -L --fail -o sevenwonders_01_banks.mp3 \
  https://www.archive.org/download/seven_wonders_ancient_world_1704_librivox/sevenwonders_01_banks.mp3
# 90 s span starting at 00:01:00 (after the LibriVox disclaimer)
ffmpeg -ss 00:01:00 -t 90 -i sevenwonders_01_banks.mp3 \
  -ac 1 -ar 44100 -c:a pcm_s16le speech_long.wav
ffmpeg -i speech_long.wav -c:a flac -compression_level 8 speech_long_source.flac

# 3. Opus long: 48 kbps default application (Hybrid), 20 ms, VBR
sox speech_long.wav -r 48000 -c 1 tmp_long_48k_mono.wav
sox speech_long.wav -r 48000 -c 2 tmp_long_48k_stereo.wav
ffmpeg -i tmp_long_48k_mono.wav   -c:a libopus -b:a 48k -ar 48000 -ac 1 -frame_duration 20 speech_long_48k_mono.opus
ffmpeg -i tmp_long_48k_stereo.wav -c:a libopus -b:a 48k -ar 48000 -ac 2 -frame_duration 20 speech_long_48k_stereo.opus
# Opus short: 48 kbps default application (Hybrid), 20 ms, VBR (dual-mono)
sox talking.wav -r 48000 -c 2 tmp_48k_stereo.wav
ffmpeg -i tmp_48k_stereo.wav -c:a libopus -b:a 48k -ar 48000 -ac 2 -frame_duration 20 talking_48k_stereo.opus

# 4. AAC: 128 kbps target, raw ADTS, native rate.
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

for r in 8000 16000 22050 44100 88200 96000; do
  case $r in 8000) n=8k;; 16000) n=16k;; 22050) n=22k05;; 44100) n=44k1;; 88200) n=88k2;; 96000) n=96k;; esac
  sox speech_long.wav -r $r -c 2 tmp_long_${n}_stereo.wav
  ffmpeg -i tmp_long_${n}_stereo.wav -c:a aac -b:a 128k -ar $r -ac 2 -f adts speech_long_${n}_stereo.aac
done
ffmpeg -i speech_long.wav -c:a aac -b:a 128k -ar 44100 -ac 1 -f adts speech_long_44k1_mono.aac
```

Tool versions used: `sox` (SoX), `ffmpeg 7.1.5-0+deb13u1` (libopus + native AAC-LC).

## Verification (and one trap)

**Verify by decoding, never by the container's reported duration.** ffprobe's duration for an ADTS
file is a *bitrate-based estimate* and can be off by more than a second; the decode-back length is
authoritative.

```bash
ffmpeg -i speech_long_96k_stereo.aac -f s16le -acodec pcm_s16le dec.raw
python3 -c "import os;print(os.path.getsize('dec.raw')//2,'samples')"
# seconds = samples / channels / rate
```

**Opus Hybrid gate:** every audio packet in an Opus asset must carry a TOC config in 12–15.
Measured: `talking_48k_stereo` config 15 (1,153) + 13 (7); `speech_long_48k_mono` config 15 (all 4,501);
`speech_long_48k_stereo` config 15 (4,470) + 13 (31). A config below 12 would be SILK, i.e. the
default application did not take.

**AAC ADTS gate:** every frame must carry the stated sampling-frequency index — 8k=11, 16k=8,
22.05k=7, 44.1k=4, 88.2k=1, 96k=0 — and the stated channel configuration (1 or 2).

## SHA-256

| file | sha256 |
|---|---|
| `talking.wav` | `26c3ceacfb31a7300824a3841904f077856bdba41dafba0310c603cabb86d07f` |
| `talking_22k05_mono.wav` | `1b7ad99fbb2e28075522683b421bd75cb77cc7ac049cdcb0c91055bb11d73b02` |
| `speech_long_source.flac` | `833e07b88855ba8bae3749307a72dbc26e2c712f3c104c3225d2671959d53be6` |
| `talking_48k_stereo.opus` | `f8100c7f37437e8ea8516ca61139b5c50ed641fb3ddceb4331485ace29e61137` |
| `speech_long_48k_stereo.opus` | `dfc57c58bb0aebf68ca25a07051bed965bfe78b352c7cf05f91e7e3bd65f63d6` |
| `speech_long_48k_mono.opus` | `d363aa30114f2cdac73883b0b2a6629cb55143501b5b71db28291b9ff1a90025` |
| `talking_8k_stereo.aac` | `6988cb34f23f10b0818de4b26f320cb9bcc7d148a597aeeae1d9e9d274027e55` |
| `talking_16k_stereo.aac` | `026db0764aaa2ae9d4f9c944bd47c87a3c111d8ce3ad7490343f06a2478f48a3` |
| `talking_22k05_stereo.aac` | `d0f346fad810be04f835e6514bca09928547ce4f756db4eb3c9631aed0d3b843` |
| `talking_44k1_stereo.aac` | `499f8abec41d68b6ce89639a80a835fc9d61e8ddb051473df735f0593090f884` |
| `talking_88k2_stereo.aac` | `dc6d06486bc00b8e39cc9db568bc96751bd77a7ffd233401462d505945bcbe41` |
| `talking_96k_stereo.aac` | `08f02f01cfd5b4d82a964fadf17d3c7f1d133ab08104aad0da95e0d0ee782edf` |
| `speech_long_8k_stereo.aac` | `bc1eeda48ef83e7239fd46288bae92516461270f2a945f8e02188666b0b4b604` |
| `speech_long_16k_stereo.aac` | `98d186f5ce75fcfcedf609594ee99c163b60983a08bad87c48e864e751c7bd68` |
| `speech_long_22k05_stereo.aac` | `1cb44262968766d7da521c5fbd0687230678e61f3391162cc51d94ab118922a3` |
| `speech_long_44k1_stereo.aac` | `f6ae0b2403c512599978ec49fea78eb7a8658c38a6957cdd7515cb6ce05f2c86` |
| `speech_long_88k2_stereo.aac` | `11dd7b25e6af9041d47e1412b3d729670aacb0a07dad772a14869371529363b3` |
| `speech_long_96k_stereo.aac` | `2ac210712505f5e8efc47cfd40e80e3f3eb3cef39772a66ee3624310f75e68a1` |
| `speech_long_44k1_mono.aac` | `e2a2fb994391582a41062abf2f4cf477a17579e6475a8d2adc81e9b3a25b901f` |

These digests are verified against the files in this folder by the release manifest and by
`RIGHTS.md` §6.

## Links

[RIGHTS.md](./RIGHTS.md) · [Micro-app README](../examples/microapp/README.md) · [Flavours list](../examples/microapp/main/media/flavours.json)

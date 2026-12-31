# Architecture

Copyright (c) 2026 ***MaxK***. Licensed under the Apache License 2.0.

This document explains how `Pyramidic` works and why it is built this way. It is a rationale note,
not the integration contract: the component README owns the API, the defaults table, and the
limits, and the [FAQ](../FAQ.md) answers use questions. Measurement method and claim rules live
in [`claims.md`](claims.md). The audience is the evaluator and the DSP reader; nothing here is a
measured performance claim.

## Sections at a glance

- **Why time-stretching is not easy** — pitch vs duration, overlap-add, and why period search and fixed memory are the hard parts.
- **Flat build shape and units** — one flat set of C units compiled by both the ESP32 component and the PC library/CLI.
- **Pitch search** — rate-selected bands, the unified pyramid, the low-rate ladder, eager and lazy decimation.
- **Crossfade and grid alignment** — why synthesis snaps to a grid, how joins are aligned and weighted, and the zero-guard.
- **Timing and length accuracy** — how fractional ratios, grid residues, and flush credit keep the delivered timeline exact.
- **Paged input and direct feed** — fixed input pages, the feed/process split, and zero-staging feed from the decoder ring.
- **Output pages and backpressure** — the output page FIFO, growth, recycling, and the one-window output budget.
- **Scheduling** — compact and non-compact scheduling, the automatic rule, and the compile-time overrides.
- **Contracts** — speed, rate, and pitch capability facts, with the component README as the contract owner.
- **Memory model** — internal-RAM design, what the page rings cost, and how the page-size knobs scale them.
- **Limits and non-goals** — what v1 deliberately does not do, and how extreme-speed and flush behavior is bounded.
- **References** — upstream attribution and related documents.

## Why time-stretching is not easy

Speech has two independent properties: the pitch (the fundamental period of the waveform) and
how long it takes to say something. Playing samples faster changes both; a time-stretcher
changes duration while keeping the period.

The basic tool is overlap-add (OLA). To speed speech up, remove a short piece at a period
boundary and overlap the material before and after it. To slow speech down, insert an extra
period. The joined pieces are aligned by the detected pitch period and blended with a smooth
crossfade so the seam does not click or buzz. A wrong period cancels energy and is heard as
warble or roughness; a slow search lets the pipeline fall behind. The design therefore has three
jobs: find a stable period cheaply, join pieces with a smooth overlap, and keep audio flowing
through a small fixed memory footprint on an embedded target.

## Flat build shape and units

There is one C implementation, compiled from one flat set of source files at the component root.
The ESP32 component and the PC library/CLI build the same sources. Translation units are split
by job so each can be read and changed on its own:

| Unit | Role |
|---|---|
| `pyramidic_entry.c` | public stream entry: feed, process, read, write adapter, capacity getters |
| `pyramidic_pitch.c` | pitch-search entry and band dispatcher |
| `pyramidic_pitch_pyramid.c` | unified pitch search for rates at or above 22.05 kHz |
| `pyramidic_pitch_refine.c` | final +/-2 sample period refinement |
| `pyramidic_pitch_generic.c` | fine-only and low-rate search paths below 22.05 kHz |
| `pyramidic_decimate.c` | decimation buffers for the low-rate search |
| `pyramidic_orchestrator.c` | per-frame speed change and copy handling |
| `pyramidic_ola.c` | stereo and mono crossfade kernels |
| `pyramidic_state.c` | ratio cache, setters, and shared stream state |
| `pyramidic_input_pages.c` | input page ring and page runs |
| `pyramidic_output_pages.c` | output page FIFO and page pool |
| `pyramidic_flush.c` | end-of-input silence extension and tail shaping |
| `pyramidic_alloc.c` | stream setup, teardown, and page allocation |
| `pyramidic_hanning_lut.c` | 256-point crossfade weight table |
| `pyramidic_internal.h` | shared stream layout, geometry rules, inline helpers |
| `pyramidic.h` | standalone public C header |
| `pyramidic_element.c` / `.h` | ESP-ADF audio-element wrapper |

Placement attributes live in the source: hot kernels are pinned in fast on-chip instruction
memory on the embedded target, and cold setup or low-rate paths are kept out of the hot
instruction stream. The same code on PC sees the attributes as no-ops.

## Pitch search

The dispatcher chooses a search band from the sample rate. One fixed configuration ships in
every build; there is no user-facing search selector.

| Rate | Band | Method |
|---|---|---|
| >= 22.05 kHz (to 500 kHz) | unified pyramid | eager box-mean and 3-frame rings, masked middle stage, raw-audio fine stage |
| 16 kHz to < 22.05 kHz | PYR4 | /4 coarse, lazy /2 middle, +/-2 fine |
| 12 kHz to < 16 kHz | PYR3 | /3 coarse, lazy /2 middle, +/-2 fine |
| 8 kHz to < 12 kHz | PYR2 | /2 coarse, +/-2 fine |
| < 8 kHz | FINE_ONLY | full-rate search, no decimation, no refinement |

The unified pyramid is driven by one geometry rule for all rates at or above 22.05 kHz: the
coarse skip is `C = 3 * floor(F / 11025)` frames, where `F` is the sample rate. It is derived
from a 12-frame skip at 44.1 kHz, so 44.1 kHz and 48 kHz are ordinary `k = 4`, `C = 12` cases,
and the skip stays a multiple of three up to the 500 kHz input ceiling. The 3,675 Hz factor
comes from the telephony-age speech-bandwidth observation that speech can still be recognized
when reduced to about 3.7 kHz; 11,025 is three times 3,675, so the coarse stride stays a
multiple of the three-frame middle ring.

Search has three stages. Level 0 runs an average-magnitude-difference function (AMDF) over
C-frame box means: each box averages C frames, so one comparison cheaply tests a range of lags.
The middle stage searches the local three-frame ring inside a radius of 2C around the coarse
winner. Its masked AMDF compares only the second and fourth quarters of the comparison window
and skips the first and third, halving the taps and keeping the arithmetic inside a 32-bit
bound; the mask shape was validated by multi-source listening before adoption. The fine stage
runs on raw audio samples around the middle winner and resolves the period by at most two
samples in each direction.

The unified pyramid keeps its box-mean and three-frame rings eagerly: each new input frame
updates the rings once and every later search reads them, instead of decimating overlapping
windows again. Below 22.05 kHz the same persistent-ring idea runs at the ladder rate; there the
half-rate middle stage is lazy, building only the samples its window needs from page runs.

## Crossfade and grid alignment

Upstream Sonic re-decimates input for each search window to keep the decimated grid continuous
from one event to the next. Pyramidic avoids re-decimation: decimation is computed once into
persistent rings, and synthesis snaps its advance and crossfade boundaries to a fixed grid
(`gs`). That is the reason for grid alignment: it preserves continuity across events without
paying for downsampling again, and lets search and synthesis agree on where a period boundary
lands.

The advance through the input is the primary grid-aligned quantity; the crossfade length follows
from it. A speed-up join overlaps the old period with the next; a slow-down join stretches the
period by inserting material. The crossfade uses a Hann window table with 16-bit weights, one
weight read per output frame. Speeds between 0.5x and 2.0x combine overlap-add events with copy
steps so output length stays exact without running a stretch event on every frame. Fixed-point
ratios carry their division remainder forward, and grid residues carry the snapped-off fraction,
so fractional speeds do not accumulate a length bias.

At very high speed the crossfade length can collapse to zero. A zero-guard detects that case and
advances by one period without writing output instead of computing a zero-length window or
dividing by zero. Returning a short or empty result at extreme speed is deliberate: it is
preferred to imposing an artificial speed cap below the documented maximum.

## Timing and length accuracy

Time accuracy is less visible than throughput but real: output must stay aligned with a
timeline, so the delivered length must not drift from the ideal `input samples / speed` as
events accumulate. The mechanism has three parts. The ratio cache stores fixed-point step ratios
with a remainder carry, so each integer step cancels truncation error instead of dropping it.
Grid residue accumulators add a grid step whenever snapped-off fractions reach a whole grid
unit. At end of input, expected output length is pending output plus the remaining input scaled
by the speed ratio, with pending copy frames counted one-for-one; flush extends the tail with
silence only as far as needed to produce that length and truncates any excess. The same expected
length is available to the element so it can drain while flushing and stop at the right frame.
Measurement method and the scope of the public time-accuracy statement are in
[`claims.md`](claims.md).

## Paged input and direct feed

The core keeps input in a ring of fixed-size pages. The page size is fixed at 2,048 bytes in
the shipped build (shown read-only in micro-app menuconfig), which is 512 stereo frames or
1,024 mono frames; page frames are page bytes divided by frame size, with a minimum of one
frame. Reserve pages are menuconfig-selectable in the micro-app (0–8, default three; one in the
shipped ESP32-S2 example) and sit beyond the one-window floor; each reserve page is 2,048 bytes.
Capacity is frozen when the stream opens: `ceil(W / page_frames) + reserve` pages, where `W` is
the search window. Pages are linked while queued and recycled after consumption, so the DSP
reads page runs directly and never needs a contiguous copy of the input or a shift after each
consume.

The reason for pages is the embedded target. Upstream Sonic keeps one contiguous growable input
buffer and moves the tail after each consume; Pyramidic replaces that with fixed blocks. Fixed
blocks lower memory use (the compact scheduling path for inputs above 48 kHz depends on that),
and recycled pages avoid heap fragmentation from growing and shifting large buffers at any
sample rate; both matter on a microcontroller with a small internal heap.

The feed and process halves are separate calls. Feeding appends frames up to the free space
reported by `pyramidicInputCapacity()` minus `pyramidicInputBacklog()`; processing runs one DSP
pass over queued pages. The public contiguous write path loops feed and process over the ring,
so an ordinary caller need not know about pages. On ESP32, the element reads the decoder ring
straight into the free space of the core input ring, with no staging buffer between them. Its
default tick shape, atomic mode, fills the ring then runs one process pass and one drain pass
per tick; the input-read wait defaults to 10 ms.

## Output pages and backpressure

Output is a first-in, first-out queue of fixed-size page blocks. One page is allocated at open
by default; the queue grows on demand and recycles consumed pages through a free list. Pages are
never freed before the stream closes. Reasons match the input side: a contiguous output buffer
would grow, move, and fragment the heap as audio queues up, while fixed recycled pages keep the
steady-state path allocation-free. A FIFO also matches the streaming consumer, which drains the
oldest page first, and lets the producer stop on a page boundary without discarding work.

A single emit never spans a page boundary: a producer claims a contiguous run in the current
page and rotates to a fresh page when it is full. Truncation at flush cuts a page's fill in
place and recycles the pages behind it, with no heap operation. The output budget bounds how
much a single pass may produce; the element sets it to one search window, so each process pass
emits at most one window and the drain pass empties it before the next pass. When the consumer
is slower, pages queue and grow; when the queue is full or the sink refuses, the element stops
producing and resumes after a drain. Nothing is dropped. Page size defaults to the largest
single emit, and the optional half-window setting sets it directly.

## Scheduling

The core has two synthesis schedules: non-compact and compact. They produce the same output;
they differ only in how a pass's synthesis work is bounded. Non-compact runs a normal pass over
queued input. Compact caps synthesis per pass: it can pause in the middle of a crossfade and
resume the same frame on the next pass, bounding memory and work held between a process and a
drain at high sample rates.

The automatic rule uses compact scheduling for stereo streams above 48 kHz; elsewhere it uses
non-compact. Compile-time definitions can force either schedule on or off, one at a time, for
integration experiments. The shipped build uses the automatic rule and exposes no user-facing
choice.

## Contracts

The contract is stated and owned by the [component README](../components/pyramidic/README.md).
The architecture uses those facts and does not restate the tables:

- Speed: core, PC, and element accept 0.1x to 64x.
  The 64x cap is a safety backstop above the operating ceiling, not a claim
  about a board.
- Rates: the core accepts 1 kHz to 500 kHz; shipped media and the validated
  envelope cover 8 kHz to 96 kHz, mono or stereo.
- Pitch: the pitch control is accepted for compatibility within its window
  and clamped to 1.0 in 1.0.0; pitch shifting is not implemented.
- Exactly 2.0x is the boundary between integer skip/advance handling at or
  above 2.0x and interleaved fractional handling between 0.5x and 2.0x.

## Memory model

The page rings are sized in internal SRAM and need no PSRAM. This is a design fact: every working
buffer is bounded by the search window and page geometry, not by audio length. The shipped
defaults are chosen to work well for typical uses; tune them only when a build's memory or burst
needs differ. At the default 2,048-byte input page the input pool stays near 10 to 20 KB across
supported rates and channels (for example, 7 pages at 48 kHz stereo and 10 pages at 96 kHz
stereo). The output pool starts with one page and grows only when the consumer falls behind.

In the shipped build the input page size is fixed at 2,048 bytes and the reserve page count is
the micro-app knob (0–8, default 3; ESP32-S2 1); output page size and start pages are build-recipe
knobs. Memory scales with those values. Smaller pages lower the footprint and make blocks finer;
larger pages give more burst slack per page. The search window `W` is twice the maximum period
(the 65 Hz floor), snapped to the active grid; it is about 1,476 frames at 48 kHz and bounds the
input floor, output budget, and working scratch.

## Limits and non-goals

- v1 is a time-stretcher. Pitch shifting, resampling, chord pitch, more than
  two channels, DAW/plugin packaging, and Arduino packaging are out of scope.
- The 64x cap is a safety bound, not a measured board speed. It is
  effectively no practical bound compared with the 20x reference we found too
  limiting in some test scenarios. At extreme speeds the zero-guard may
  return a short or empty stream by design.
- A rate or channel change on an already-open stream recreates the engine and
  drops in-flight audio; stop or pause the pipeline before calling
  `pyramidic_element_set_info()` (not safe to call concurrently with element
  processing). The resampler field is accepted and ignored.
- At end of input, flush extends the tail with silence in bounded chunks and
  shapes output to the expected length. A sink that refuses drains for 50
  consecutive ticks ends the flush cleanly instead of wedging the task.
- There is no support contract and no roadmap promise. Feedback goes through
  the [project issue tracker](https://github.com/MaxK-Pyramidic/pyramidic/issues).

## References

- Bill Cox, Sonic — the upstream time-stretching library Pyramidic is
  derived from: <https://github.com/waywardgeek/sonic>. See
  [`NOTICE`](../NOTICE) for the upstream licence and attribution.
- Espressif ESP-ADF v2.7, including the `audio_sonic` reference element.
- Espressif ESP-IDF 5.1.6, the framework version the example uses.
- Related documents: [component README](../components/pyramidic/README.md),
  [FAQ](../FAQ.md), [claims](claims.md), [root README](../README.md).

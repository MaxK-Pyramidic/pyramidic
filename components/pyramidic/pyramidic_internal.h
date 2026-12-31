/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef PYRAMIDIC_INTERNAL_H
#define PYRAMIDIC_INTERNAL_H

/* Shared internal header: stream layout, geometry knobs, page-ring state,
and the inline math helpers shared by the core translation units. */

#include <stddef.h>
#include <stdint.h>
#include "pyramidic.h"

/* Memory placement: IRAM_ATTR pins hot leaf kernels in fast on-chip RAM
(no-op off-device). PYRAMIDIC_COLD_SECTION moves cold code (init/teardown,
setters, flush, <22.05 kHz low-rate paths, off-path mono, cold element logs)
out of the hot instruction stream so it does not compete for hot-loop I-cache
lines. Cold code still executes from flash; only its placement changes. */
#ifdef ESP_PLATFORM
#include "esp_attr.h"
/* Rationale: the custom .flash.text.cold section has no linker-script entry,
so its alignment is target-default. Xtensa tolerates that; RISC-V image
creation does not (misaligned instruction stream), so RISC-V uses plain
noinline in default flash text and C3/C6 link and boot. */
#if defined(CONFIG_IDF_TARGET_ARCH_RISCV) || defined(__riscv)
#define PYRAMIDIC_COLD_SECTION __attribute__((noinline))
#define PYRAMIDIC_FLASH_PERF_SECTION __attribute__((noinline))
#else
#define PYRAMIDIC_COLD_SECTION __attribute__((section(".flash.text.cold"), noinline, cold))
/* Flash-resident rate-specific kernel (e.g. >48 kHz L2): stays out of IRAM
without __attribute__((cold)), preserving -O3 hardware loops and inlining. */
#define PYRAMIDIC_FLASH_PERF_SECTION __attribute__((section(".flash.text.cold"), noinline))
#endif
#else
#define IRAM_ATTR
#define PYRAMIDIC_COLD_SECTION __attribute__((noinline, cold))
#define PYRAMIDIC_FLASH_PERF_SECTION __attribute__((noinline))
#endif

/* Upstream-derived constants, kept verbatim from the reference header (no
DSP change); only the names use the product spelling below.
- AMDF decimation target: the generic path sets pitchSkip = sampleRate /
4000, one AMDF entry per 1/4000 s of input. Any 3700-4000 Hz target is
psychoacoustically fine; the pyramid leans on that margin at 44.1 kHz,
where the 12-sample skip lands at ~3.7 kHz.
- Pitch bounds: the 65 Hz floor guards the range search against overflow
(below 65 a candidate can overflow the search window); the 400 Hz ceiling
is the highest expected voice pitch.
- Volume/speed/pitch-setting/sample-rate bounds: the conservative clamp
envelope of the upstream library (including 500 kHz max sample rate), kept
as the reference envelope where the released contracts clamp differently
(see the clamp map below). Note: MAX_VOLUME (100.0) saturates silently
above 16.0x in the Q12 volume path (see stream->volume). */
#ifndef PYRAMIDIC_MIN_PITCH
#define PYRAMIDIC_MIN_PITCH 65
#endif
#ifndef PYRAMIDIC_MAX_PITCH
#define PYRAMIDIC_MAX_PITCH 400
#endif
#define PYRAMIDIC_MIN_VOLUME 0.01f
#define PYRAMIDIC_MAX_VOLUME 100.0f
#define PYRAMIDIC_UPSTREAM_MIN_SPEED 0.05f
/* Integer backing constant so _Static_assert checks stay ISO C11 ICEs. */
#define PYRAMIDIC_UPSTREAM_MAX_SPEED_INT 20
#define PYRAMIDIC_UPSTREAM_MAX_SPEED ((float)PYRAMIDIC_UPSTREAM_MAX_SPEED_INT)
#define PYRAMIDIC_UPSTREAM_MIN_PITCH_SETTING 0.05f
#define PYRAMIDIC_UPSTREAM_MAX_PITCH_SETTING 20.0f
#define PYRAMIDIC_MIN_SAMPLE_RATE 1000
#define PYRAMIDIC_MAX_SAMPLE_RATE 500000
#define PYRAMIDIC_AMDF_FREQ 4000

/* Atomic dispatch predicate macro: couples buffer fill, buffer sizing, and
pitch search routing. Evaluates to 1 for the unified pyramid (>=22.05 kHz,
up to the 500 kHz input ceiling), 0 for the low-rate ladder (<22.05 kHz). */
#ifndef PYRAMIDIC_IS_PYRAMID_RATE
#define PYRAMIDIC_IS_PYRAMID_RATE(r) ((r) >= 22050)
#endif

/* Shared search-dispatch predicate: fill dispatch and pitch dispatch
MUST agree — a buffer is filled iff the search that reads it will run. Pyramid
search runs for mono AND stereo at all >=22.05 kHz rates (using its own eager
bC/s3 ring in skipNBuf/skip3Buf, so legacy skipN fill is skipped); the
low-rate ladder covers <22.05 kHz. */
#ifndef PYRAMIDIC_USES_PYRAMID_SEARCH
#define PYRAMIDIC_USES_PYRAMID_SEARCH(s) \
  (PYRAMIDIC_IS_PYRAMID_RATE((s)->sampleRate))
#endif

/* 2.0x handling boundary predicate: adopted high alignment keeps the >= 2.0x
integer-skip/advance boundary at exactly 2.0x (matching the search and compact-bound
predicates). Kept as a one-line macro so simple line/brace scanners see
each branch brace cleanly. */
#define PYRAMIDIC_IS_GE2X_HANDLING(S) ((S) >= 65536)

/* Low-rate search ladder and unified pyramid bands. The band predicate is the
single source of truth for fill, search, allocation, and advance geometry:
<8 kHz     FINE_ONLY  full-rate skipN (gs=1), no refinement
8-<12 kHz  PYR2       /2 coarse + ±2 fine
12-<16 kHz PYR3       /3 coarse + lazy /2 middle + ±2 fine
16-<22.05  PYR4       /4 coarse + lazy /2 middle + ±2 fine
>=22.05    PYRAMID    unified C-frame coarse (C=3*floor(F/11025), equivalently
F/3675 floored to multiple of 3; C=6..135 up to 500 kHz) + eager exact
bC + k*s3 ring + q1+q3 masked L1 radius 2C (uint64_t >48 kHz) + ±2 fine;
crossfade gs=3 and advance lattice C (44.1 & 48 kHz are ordinary k=4, C=12
cases). */
enum {
  PYRAMIDIC_SEARCH_FINE_ONLY = 0,
  PYRAMIDIC_SEARCH_PYR2      = 2,
  PYRAMIDIC_SEARCH_PYR3      = 3,
  PYRAMIDIC_SEARCH_PYR4      = 4,
  PYRAMIDIC_SEARCH_PYRAMID   = 6
};

static inline int pyramidicSearchBand(int sampleRate) {
  if (PYRAMIDIC_IS_PYRAMID_RATE(sampleRate)) return PYRAMIDIC_SEARCH_PYRAMID;
  if (sampleRate < 8000)  return PYRAMIDIC_SEARCH_FINE_ONLY;
  if (sampleRate < 12000) return PYRAMIDIC_SEARCH_PYR2;
  if (sampleRate < 16000) return PYRAMIDIC_SEARCH_PYR3;
  return PYRAMIDIC_SEARCH_PYR4;
}

/* Unified pyramid coarse skip: k = floor(F/11025), C = 3*k (equivalently
F/3675 rounded down to a multiple of 3, derived from skip=12 at 44.1 kHz).
Thresholds: 22050->6, 33075->9, 44100->12, 48000->12, 55125->15, 66150->18,
77175->21, 88200->24, 96000->24, 110250->30, up to 500000->135.
The three grids stay separate: C is the coarse stride and advance lattice,
s3=3 is the fixed middle-stage cell, and gridSnapSkip (gs=3 on PYRAMID;
pitchSkip on low-rate ladder) is the crossfade/advance regulation grid. */
static inline int pyramidicCoarseK(int sampleRate) {
  return sampleRate / 11025;
}
static inline int pyramidicCoarseSkip(int sampleRate) {
  return 3 * pyramidicCoarseK(sampleRate);
}

/* A-first advance snap: nearest gs multiple. The advance is the primary
grid-aligned quantity; the crossfade length is derived from it as
advance - period. */
static inline __attribute__((always_inline)) int afSnapAdvance(int raw, int gs) {
  return ((raw + (gs >> 1)) / gs) * gs;
}

/* Linkage toggle: empty in the normal multi-TU build (external linkage across
translation units); a single-TU build defines it as 'static' for file-local
visibility and inlining. */
#ifndef PYRAMIDIC_INTERNAL_STATIC
#define PYRAMIDIC_INTERNAL_STATIC
#endif

#ifndef CLAMP
#define CLAMP(val, min, max)                                                   \
  ((val) < (min) ? (min) : (val) > (max) ? (max) : (val))
#endif

/* 64/32-bit unsigned divide (Knuth Algorithm D, radix 2^16), composed from
32-bit divide and multiply steps so 32-bit targets need no 64-bit soft-divide
helper. Exact whenever the quotient fits 32 bits; d == 0 returns 0 and quotient
overflow saturates to 0xFFFFFFFF. */
static inline __attribute__((always_inline)) uint32_t pyramidicDiv64_32(uint64_t n, uint32_t d) {
    if (d == 0) return 0;
    if ((n >> 32) == 0) return (uint32_t)n / d;
    if ((n >> 32) >= d) return 0xFFFFFFFF;

    uint32_t s = __builtin_clz(d);
    d <<= s;
    uint32_t v1 = d >> 16;
    uint32_t v0 = d & 0xFFFF;

    n <<= s;
    uint32_t un32 = (uint32_t)(n >> 32);
    uint32_t un10 = (uint32_t)n;
    uint32_t un1 = un10 >> 16;
    uint32_t un0 = un10 & 0xFFFF;

    uint32_t q1 = un32 / v1;
    uint32_t r1 = un32 % v1;
    while (q1 >= 0x10000 || (uint64_t)q1 * v0 > ((uint64_t)r1 << 16 | un1)) {
        q1--; r1 += v1;
        if (r1 >= 0x10000) break;
    }

    uint32_t rem = (uint32_t)((uint64_t)un32 << 16 | un1) - q1 * d;
    uint32_t q0 = rem / v1;
    uint32_t r0 = rem % v1;
    while (q0 >= 0x10000 || (uint64_t)q0 * v0 > ((uint64_t)r0 << 16 | un0)) {
        q0--; r0 += v1;
        if (r0 >= 0x10000) break;
    }

    return (q1 << 16) | q0;
}

/* Signed variant: negative quotients truncate toward zero (divide the
magnitude, then negate). */
static inline __attribute__((always_inline)) int32_t pyramidicDiv64_32_signed(int64_t n, int32_t d) {
    if (d == 0) return 0;
    if (n >= 0) return (int32_t)pyramidicDiv64_32((uint64_t)n, (uint32_t)d);
    return -(int32_t)pyramidicDiv64_32((uint64_t)-n, (uint32_t)d);
}

/* Fast 32-bit stereo downmix: sums left and right 16-bit channels from packed u32_alias */
static inline __attribute__((always_inline)) int32_t lr2m(uint32_t lr) {
  return (int32_t)(int16_t)lr + (int32_t)(int16_t)(lr >> 16);
}

/* u32_alias is the may-alias uint32_t pointer for stereo-packed access,
shared here so the stereo OLA and fine-refine kernels use one definition.
__may_alias keeps GCC from breaking type-punning (paired word loads on
target). */
typedef uint32_t __attribute__((__may_alias__)) u32_alias;

/* TU separation: large kernels live in .c files; header-inline would
duplicate them into every caller. Only tiny helpers stay header-inline. */

/* Minimum fine-search window (guard): 32 frames ≈ 0.67 ms at 48 kHz. Prevents
AMDF noise correlation and a zero-length window (division by zero at high
speed). */
#ifndef FINE_WIN_FLOOR
#define FINE_WIN_FLOOR 32
#endif

/* FINE32_WINDOW_MAX: fast-path threshold for swFineWinsRefine() 32-bit
cross-multiplication. Compares error rates (dm / w < bestDiff / bestW)
division-free as (dm >> 5) * bestW < (bestDiff >> 5) * w. On 32-bit Xtensa
LX6 this replaces the 64-bit emulation with 32-bit multiplies. Covers every
window at or below 48 kHz (maxPeriod <= 738); above 48 kHz, windows above 738
fall back to uint64. Bound: the largest per-tap delta is 131,070 (stereo
L+R sum), so the largest product is 738 * (131070/32) * 738 ≈ 2.23B < 2^32. */
#ifndef FINE32_WINDOW_MAX
#define FINE32_WINDOW_MAX 738
#endif

/* Shared q1+q3 masked AMDF geometry: b0=ceil(W/4), b1=ceil(W/2),
b2=ceil(3W/4); evaluates q1=[b0,b1) and q3=[b2,W) while skipping q0=[0,b0)
and q2=[b1,b2), with n=|q1|+|q3|. Coupled directly to
PYRAMIDIC_HS13_MASK_MAX_N(W) and the 32-bit overflow bound used by
swFineWinsRefine() / swFineWinsWide() in pyramidic_pitch_refine.c. */
typedef struct {
  int q1Start, q1Len, q3Start, q3Len, n;
} swHs13P0Geom;

static inline void swHs13P0Geometry(int W, swHs13P0Geom *g) {
  if (W < 4) {
    g->q1Start = 0;
    g->q1Len = 0;
    g->q3Start = 0;
    g->q3Len = 0;
    g->n = 0;
    return;
  }
  int b0 = (W + 3) >> 2;
  int b1 = (W + 1) >> 1;
  int b2 = (3 * W + 3) >> 2;
  g->q1Start = b0;
  g->q1Len = b1 - b0;
  g->q3Start = b2;
  g->q3Len = W - b2;
  g->n = g->q1Len + g->q3Len;
}

/* Mask-density contract for q1+q3 masked AMDF: active taps n(W) <= W / 2 for
every W >= 0. Update this macro if the mask geometry above ever changes; the
static assert enforces swFineWinsRefine() 32-bit safety through 96 kHz
(maxPeriod <= 1476, worst-case product 2.23B < 2^32). */
#define PYRAMIDIC_HS13_MASK_MAX_N(W) ((W) >> 1)
#define PYRAMIDIC_FINE32_MASKED_PERIOD_MAX (2 * FINE32_WINDOW_MAX)
_Static_assert(PYRAMIDIC_HS13_MASK_MAX_N(PYRAMIDIC_FINE32_MASKED_PERIOD_MAX) <= FINE32_WINDOW_MAX,
               "HS13 mask density changed: re-verify swFineWinsRefine() 32-bit overflow bound");

/* Evaluation window: the full candidate period at or below 2.0x; above 2.0x,
the gs-snapped crossfade stretch, floored at min(cand, FINE_WIN_FLOOR).
Division-free via skipRatioQ8 and the gridSnapInvMagic reciprocal. */
static inline __attribute__((always_inline)) int computeFineWindow(int cand, int isAbove2x, int skipRatio, int gs, uint32_t invMagic) {
  /* At or below 2.0x the window is the full candidate period. */
  if (!isAbove2x) return cand;
  /* Scale the candidate by the Q8 skip ratio: (cand * skipRatio) / 256 is the
  OLA crossfade length, where the incoming period at samples+cand overlaps the
  outgoing period at samples. */
  int rawNew = (cand * skipRatio) >> 8;
  /* Snap to the gs grid with the ceil(2^32/gs) reciprocal, divide-free:
  gs * (rawNew / gs). */
  int snappedNew = gs * (int)((uint64_t)(uint32_t)rawNew * invMagic >> 32);
  /* Dynamic floor min(cand, FINE_WIN_FLOOR): enough correlation samples for
  short periods without overshoot. */
  int floorVal = cand < FINE_WIN_FLOOR ? cand : FINE_WIN_FLOOR;
  /* Prevent collapse at high speeds (>2.0x): avoids spurious pitch picks and
  a zero-length window. */
  if (snappedNew < floorVal) snappedNew = floorVal;
  /* Defensive cap: the scaled stretch is already shorter than cand at >2.0x. */
  if (snappedNew > cand) snappedNew = cand;
  return snappedNew;
}

/* Integer clamp bounds for setters (Q15: 32768 = 1.0x, Q8: 256 = 1.0x),
compile-time only — no float at run time. */
#define PYRAMIDIC_MIN_SPEED 0.1f
#define PYRAMIDIC_MIN_SPEED_Q15 ((int)(PYRAMIDIC_MIN_SPEED * 32768.0f))
#define PYRAMIDIC_UPSTREAM_MAX_SPEED_Q15 (PYRAMIDIC_UPSTREAM_MAX_SPEED_INT * 32768)
#define PYRAMIDIC_MIN_PITCH_SETTING_Q8  ((int)(PYRAMIDIC_UPSTREAM_MIN_PITCH_SETTING * 256.0f))
#define PYRAMIDIC_MAX_PITCH_SETTING_Q8  ((int)(PYRAMIDIC_UPSTREAM_MAX_PITCH_SETTING * 256.0f))
#define PYRAMIDIC_MIN_VOLUME_SETTING_Q15 ((int)(PYRAMIDIC_MIN_VOLUME * 32768.0f))
#define PYRAMIDIC_MAX_VOLUME_SETTING_Q15 ((int)(PYRAMIDIC_MAX_VOLUME * 32768.0f))

/* Clamp map — who owns the speed floor and ceiling:
The core, PC, and element share one speed floor, PYRAMIDIC_MIN_SPEED (0.1x).
PYRAMIDIC_UPSTREAM_MIN_SPEED (0.05x) is the upstream reference value, not the
released floor. PYRAMIDIC_UPSTREAM_MAX_SPEED (20.0x) is the upstream
reference value; it is never the release cap. The core speed setter clamps to
PYRAMIDIC_MAX_SPEED (64.0x), and the element guard enforces the same
limits. 64x keeps skipRatioQ8 = 4 (safe range); the Q8 ratio reaches its last
nonzero step (1) at 257x, and above it the crossfade collapses into the
zero-guard. Sonic (ADF audio_sonic) is a separate reference element, capped
at 8.0x. */
#define PYRAMIDIC_MAX_SPEED_INT 64
#define PYRAMIDIC_MAX_SPEED ((float)PYRAMIDIC_MAX_SPEED_INT)
#define PYRAMIDIC_MAX_SPEED_Q15 (PYRAMIDIC_MAX_SPEED_INT * 32768)

/* Rationale: guard the layering. A base edit or a future cap change that
inverts the order would silently make the reference the release bound. */
_Static_assert(PYRAMIDIC_MAX_SPEED_Q15 > PYRAMIDIC_UPSTREAM_MAX_SPEED_Q15,
               "product cap must exceed the upstream base reference");

/* Public stream handle, API declarations, speed contract getters, and float
bridges live in pyramidic.h (included above). */

/* Allocator hook; aligned zero-init override. */
PYRAMIDIC_INTERNAL_STATIC void *pyramidicCalloc(int num, int size);
/* Allocator hook; aligned copy-and-free override. */
PYRAMIDIC_INTERNAL_STATIC void *pyramidicRealloc(void *p, int oldNum, int newNum,
                                         int size);
/* Allocator hook; free override. */
PYRAMIDIC_INTERNAL_STATIC void pyramidicFree(void *p);

/* Stream buffer allocation. */
PYRAMIDIC_INTERNAL_STATIC int
pyramidicAllocateStreamBuffers(pyramidicStream stream, int sampleRate, int numChannels);
/* Stream buffer teardown. */
PYRAMIDIC_INTERNAL_STATIC void pyramidicFreeStreamBuffers(pyramidicStream stream);
/* Output grow hook. */
PYRAMIDIC_INTERNAL_STATIC int pyramidicEnlargeOutputBufferIfNeeded(pyramidicStream stream,
                                                      int numSamples);
/* Paged-output helper shared by the stereo and mono copy paths: claim a
contiguous run in the current output page, rotating to a fresh page when the
current one is full. Returns NULL when no page can be allocated or no room is
available; callers then stop and resume after the drain. roomOut receives the
usable frames in the returned run. */
PYRAMIDIC_INTERNAL_STATIC short *pyramidicOutputClaim(pyramidicStream stream, int want,
                                              int *roomOut);
/* Input grow hook. */
int pyramidicEnlargeInputBufferIfNeeded(pyramidicStream stream, int numSamples);
/* Bulk copy hook. */
PYRAMIDIC_INTERNAL_STATIC int pyramidicCopyInputToOutput(pyramidicStream stream, int numSamples);
/* Input removal hook. */
PYRAMIDIC_INTERNAL_STATIC void pyramidicRemoveInputSamples(pyramidicStream stream,
                                              int numSamples);
struct pyramidicDownmixedFineSearchBuffers {
  /* Retained for layout; both pointers are always NULL (downmix is on-the-fly). */
  short *downSampleBuffer;
  short *downmixBuffer;
};

/* Paged input geometry knobs. These two macros are the single definition; the
input-page TU has no local fallback. 2,048 B is the one shipped shape and keeps
the whole input pool near 10–20 KB across the supported rates and channel
counts (e.g. 7 pages at 48 kHz stereo, 10 pages at 96 kHz stereo). The app pins
both values for its build; a pin must equal these defaults.
- PYRAMIDIC_INPUT_PAGE_BYTES: one input page in bytes, rounded down to whole
frames at the stream's channel count.
- PYRAMIDIC_INPUT_RESERVE_PAGES: extra capacity pages above the W floor for
feed/drain burst slack; capacity is frozen at the first ensure
(capPages = ceil(W/page) + reserve). */
#ifndef PYRAMIDIC_INPUT_PAGE_BYTES
#define PYRAMIDIC_INPUT_PAGE_BYTES 2048
#endif
#ifndef PYRAMIDIC_INPUT_RESERVE_PAGES
#define PYRAMIDIC_INPUT_RESERVE_PAGES 3
#endif

/* Paged output: the queue is a FIFO of page blocks; pages are allocated on
demand and recycled, never freed before stream close.
Geometry knobs:
- PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS: 0 = auto (gs-grid-rounded page
that holds the largest single emit, 741 frames at 48 kHz stereo). N >= 1
requests a gs-grid-rounded page of ceil(N * W / 2) frames, clamped up to that
emit floor: N=1 equals auto, N=2 equals one full window W.
- PYRAMIDIC_OUT_START_PAGES: pages pre-allocated at stream open (>= 1).
The ring grows freely afterwards. */
#ifndef PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS
#define PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS 0
#endif
#ifndef PYRAMIDIC_OUT_START_PAGES
#define PYRAMIDIC_OUT_START_PAGES 1
#endif

struct pyramidicOutputPage {
  struct pyramidicOutputPage *next;
  short *data;   // outputPageFrames * numChannels
  int fill;      // frames written
  int readOff;   // frames consumed (head page only)
};

/* Output page pool allocation helper (cold/hot paths share this); recycle and
head-unlink live as static inline helpers below so both core and element
use one shared definition. */
PYRAMIDIC_INTERNAL_STATIC struct pyramidicOutputPage *
pyramidicOutputPageNew(pyramidicStream stream, int channels);

/* Rationale: the core input is a fixed-size page ring. Pages are
PYRAMIDIC_INPUT_PAGE_BYTES (shipped default 2,048 B, defined above);
head/tail/free mirror the output page pattern, and the pool is sized once at
stream open and recycles pages, so no large contiguous allocation is needed.
The DSP reads page runs directly; there is no contiguous input buffer
(inputBuffer is NULL). */
struct pyramidicInputPage {
  struct pyramidicInputPage *next;
  short *data;   // inputPageFrames * numChannels
  int off;       // frames consumed in the head page
  int fill;      // frames written in the tail page
};

/* Page-run source view: the DSP reads pages directly; frameOffset is relative
to the ring head (oldest unconsumed frame). */
typedef struct {
  struct pyramidicInputPage* page;
  int off;        // frame offset within page
  int left;       // valid frames remaining in this page from off
  int channels;
  const short* ptr;  // page->data + off * channels
} pyramidicInputRun;

struct pyramidicStreamStruct {
  short *inputBuffer;
  /* Current write page. Free-first setters invalidate the stream on allocation
  failure; a valid stream always has at least one preallocated output page, so
  outputBuffer == NULL marks the invalid state (feed/write/flush/process reject
  it until the caller destroys and recreates the stream). */
  short *outputBuffer;
  /* Retained for layout; always NULL. */
  struct pyramidicDownmixedFineSearchBuffers downmixedFineSearch;
  void *userData;
  int speed;
  /* Retained for struct layout; the core never reads or writes this speed
  baseline. */
  int targetSpeedQ15;
  /* Q15: 32768 = 1.0. Stored full API range; the Q12 gain path caps at 16x,
  so higher requests saturate silently. */
  int volume;

  /* Retained for struct layout (Q16.16 seconds, 65536 = 1.0 s).
  The core uses sigma-delta accumulators instead. */
  int32_t inputPlayTimeQ16; // unused: retained for struct layout
  int32_t timeErrorQ16;     // unused (zeroed on flush only): retained for layout
  int quality;
  int numChannels;
  /* Paged input: logical capacity in frames (capPages x pageFrames; the
  spare page is excluded). */
  int inputBufferSize;
  int outputBufferSize;
  int numInputSamples;
  int numOutputSamples;
  /* Paged input: pending input lives in fixed-size pages; the DSP reads page
  runs directly. No contiguous input buffer exists. */
  struct pyramidicInputPage *inputPageHead;   // oldest queued page
  struct pyramidicInputPage *inputPageTail;   // current write page
  struct pyramidicInputPage *inputPageFree;   // recycled page blocks
  int inputPageFrames;   // frames per page for this geometry
  int inputPageCount;    // queued pages
  int inputPageAlloc;    // data pages allocated (never shrinks)
  int inputPageHigh;     // queued-page high-water
  int inputPageCap;      // logical page cap (inputBufferSize / pageFrames)
  int inputPagePool;     // physical data-page limit (cap + one spare)
  /* Paged output: outputBuffer is the current write page; the logical pending
  stays numOutputSamples across all queued pages. */
  struct pyramidicOutputPage *outputPageHead;   // oldest queued page
  struct pyramidicOutputPage *outputPageTail;   // current write page
  struct pyramidicOutputPage *outputPageFree;   // recycled page blocks
  int outputPageFrames;   // page capacity in frames (auto >= largest single emit)
  int outputPageCount;    // queued pages
  int outputPageAlloc;    // data pages allocated (never shrinks)
  int outputPageHigh;     // queued high-water
  int outputWriteOff;     // fill of the tail page
  int minPeriod;
  int maxPeriod;
  int maxRequired;        // search window W in audio frames (2 * maxPeriod, grid-snapped)
  int remainingInputToCopy;
  int sampleRate;
  /* Retained for struct layout; unused in the core (pyramid search
  provides built-in stability). */
  int prevPeriod;
  int prevMinDiff;
  /* Search skip N: 1 (<8 kHz), 2/3/4 (ladder), rate/4000 (20 kHz+). At pyramid
  rates the field is informational; unified PYRAMID uses pyramidicCoarseSkip()
  (C = 6..135; 12 at 44.1/48 kHz). */
  int pitchSkip;

  int pitchQ8;           // Pitch scale in Q8 (256 = 1.0x; v1 is unity pitch only).
  int pitchInvQ8;        // Cached reciprocal 65536/pitchQ8 (256 at unity; feeds effectiveSpeedQ15).
  int effectiveSpeedQ15; // Q15: 32768 = 1.0
  /* Ratio cache (see pyramidicUpdateRatioCache()). */
  int skipRatioQ8;
  /* Exact skip target for the >2x path at every rate. The skip is a fraction
  of a period, stored in Q16 sample units (65536 units = one sample). Two carries
  remove the two losses that would otherwise shorten the output:
  - skipFractionQ16 keeps the fractional part of period * ratio, so the
  per-frame integer floor does not lose time;
  - skipRatioRem keeps the remainder of the ratio division itself, and
  skipCompAcc adds period * rem each frame. When the sum reaches one whole
  sample (skipCompThreshold = (S - U) * 65536), the handler adds that sample,
  so the emitted ratio is exact on average rather than limited to 1/65536 of a
  sample per period. The kick is rare (about one per 330 frames at 2.5x with
  P=300) and is zero at 2.0x/3.0x, where the division is exact, so those cells
  stay bit-identical. The extra sample raises the emitted length N and the
  advance A = P + N together; the grid snap carries it like its other residues,
  so the OLA boundary stays sample-continuous. Used at every rate above 2.0x;
  the Q8 ratio remains the pitch-search window. */
  uint32_t skipRatioQ16;
  uint32_t skipFractionQ16;
  uint32_t skipRatioRem;
  uint64_t skipCompAcc;
  uint64_t skipCompThreshold;
  /* Exact fractional copy ratios for the 1.0-2.0x speed-up and 0.5-1.0x
  slow-down branches. Each ratio is a Q16 count of copy samples per period
  (65536 units = one sample); the division remainder is kept and scaled by the
  period into compAcc each frame, kicking one extra sample when the accumulated
  remainder reaches the denominator scaled by 2^16 (compThreshold = (speed
  delta) << 16). Bounds: denominator >= 1, so the worst-case ratio at 2.0x +/- 1
  Q15 unit is 2,147,418,112 (fits uint32); period <= maxPeriod <= 7692 makes
  period * ratio <= 1.66e13 (fits uint64) and bounds the kick to at most one per
  frame. Both pairs are zero outside their fractional domain (unity, <=0.5x, or
  >=2.0x), and compAcc resets on every ratio-cache update, speed/pitch change,
  and pipeline reset. */
  uint32_t remSkipRatioQ16;        /* fractional speed-up copy ratio, Q16 samples/period */
  uint32_t remSkipRatioRem;        /* ratio-division remainder, cancelled by the kick */
  uint64_t remSkipCompAcc;         /* accumulated period * remainder, kick at threshold */
  uint64_t remSkipCompThreshold;   /* (S - U) << 16 = one Q16 sample in remainder units */
  uint32_t remInsertRatioQ16;      /* fractional slow-down copy ratio, Q16 samples/period */
  uint32_t remInsertRatioRem;      /* ratio-division remainder, cancelled by the kick */
  uint64_t remInsertCompAcc;       /* accumulated period * remainder, kick at threshold */
  uint64_t remInsertCompThreshold; /* (U - S) << 16 = one Q16 sample in remainder units */

  /* --- Sigma-Delta Phase & Grid Residue Accumulators ---
  In Pyramidic, "sigma-delta" denotes first-order error-diffusion phase accumulators
  that prevent long-term timing drift caused by integer truncation and grid
  alignment. */

  /* Fractional slow-down copy-phase accumulator in true Q16 units (0..65535);
  one whole copy sample is 65536, carried into the slowdown copy count each
  frame. int32_t for headroom; reset on speed/pitch change, flush, and pipeline
  reset. */
  int32_t outputPhaseErrorQ16;

  /* Grid-snap OLA residue: accumulates samples lost when snapping crossfade
  length (newSamples) to a multiple of gs (gridSnapSkip); emits +gs when the
  accumulated error reaches gs. */
  int32_t gridSnapResidueQ0;

  /* Deep-slow insert residue: carries the fractional part of N_s = P*S/(1-S)
  so the integer crossfade/advance pair averages to the exact upstream insert.
  Without it, floor(N_s) biases the output length at small N_s (e.g. 400 Hz
  at 0.1x). */
  int32_t slowInsertResidue;

  /* Advance-grid regulation residue: remainder deferred when the fallback
  rounds the raw advance down to the active grid (gs=1/2/3/4 on the low-rate
  ladder; 3 on unified PYRAMID). Reset whenever circularHead is zeroed (rate
  change, flush, or window exhaustion). */
  int8_t grid3AdvanceResidue;

  /* Coordinated fractional copy grid residue (Q16 samples): accumulates the
  exact copy target and emits grid-aligned copy lengths. Bounded by grid * 65536
  (8,847,360 at the coarsest grid 135), int32-safe.
  Rationale: the copy start is sacred (OLA crossfade end + 1); the OLA
  advance A and copy end (A+C) must both stay on the search grid so the
  decimation groups start on the global grid. The copy length C is the one
  degree of freedom that absorbs grid rounding without breaking either
  invariant; first-order error-diffusion keeps cumulative timing exact with a
  bounded carry. */
  int32_t copyGridResidueQ16;

  /* A-first speed-up state (all integer speed-up, S >= 2x). gridAdvanceResidue
  is the global advance sigma-delta: A = snap_gs(P + N + residue). It is not
  reset on fill-window exhaustion; only on rate/geometry change, flush, and
  slow-mode transitions. advanceIsExact tells the orchestrator that the handler
  already produced the exact advance (A-first speed-up is gs-aligned; slowdown
  is upstream N_s / exact P, C) and it must not re-regulate it with the
  advance-regulation fallback. */
  int gridAdvanceResidue;
  int advanceIsExact;

  /* Slowdown local-search mode: 1 while effective speed < 1.0 and the
  per-frame head-0 re-decimated search is active. The universal decimation
  grid (UDG) ring is not maintained in this mode; the first speed-up frame
  re-anchors it (circularHead/monoFilledCount/residues = 0). */
  int slowSearchActive;

  /* --- Double-Circular Decimated Buffer State --- */
  /* Valid input frames populated in skip3/skipN (0 to maxRequired). */
  int monoFilledCount;

  /* Ring-buffer read head in raw input frames (0 to maxRequired - 1). Offset
  into decimated buffers is circularHead / gs (e.g. circularHead / 3 for
  skip3Buf). Advances by frame advance modulo maxRequired; mirror-write layout
  ensures contiguous linear reads without wrapping or memmove. */
  int circularHead;

  /* Linear 3-frame box means [skip3BufSize]; lazy /2 search scratch on
  PYR3/PYR4 and the eager s3 ring on unified PYRAMID (>=22.05 kHz: halves hold
  n3 = maxRequired/3 main/mirror entries; k = C/3 s3 entries per C-box).
  NULL/0 on FINE_ONLY and PYR2. */
  int16_t *skip3Buf;
  int       skip3BufSize;

  /* Crossfade/OLA snap modulus (gridSnapSkip): 1/2/3/4 for
  FINE_ONLY/PYR2/PYR3/PYR4, 3 for unified PYRAMID (>=22.05 kHz). */
  int       gridSnapSkip;
  uint32_t  gridSnapInvMagic;        // reciprocal of gridSnapSkip (division-free snap); 0 at gs=1

  /* Grid snap principle: snapping the OLA crossfade window to the gs-grid
  avoids re-decimating the overlapping tail (~2x period per frame). Pitch
  phase continuity across frames is kept sacred as in the upstream library;
  quantizing the crossfade window length to a multiple of gs is smoothly
  bridged by Hanning OLA, while sigma-delta on gridSnapResidueQ0 keeps
  long-term sample throughput exact with no timing drift. */
  /* [2 * skipNBufSize + 2*gs]: skipN decimation ring, or unified bC ring. */
  int16_t  *skipNBuf;
  int       skipNBufSize;            // per half: maxRequired/C on PYRAMID, else maxRequired/gs

  /* Rationale: sub-range production budget in frames. 0 is the default
  (legacy scheduling, no stop — batch tools behave exactly as before). The
  pull element sets its budget explicitly (W, or narrower for testing). When
  > 0, the budget schedules passes, never truncates frames: each frame is
  emitted whole, the pass stops after the frame that reaches the cap, and
  pending may exceed the budget by at most one frame (a frame larger than the
  cap is still emitted whole). OLA phase continues across passes so output is
  bit-identical. Residue updates stay once per frame, at frame end. High-water
  must stay >= W (one full window) or the pump stalls: backlog too small to
  process, too big to feed. */
  int outputBudget;
  /* Rationale: stereo above 48 kHz runs compact (input W, output W, capped
  reads, element-fed flush) while 48 kHz and below plus all mono stay on the
  normal path. compactMode is refreshed at each pyramidicProcessStreamInput entry
  (rate/channel changes do not refresh it — recompute, never cache across
  calls). pendingPeriod + pendingGen + searchGen form the
  deferred-frame cache: a frame that does not fit is left at position 0 with
  its pitch cached; the next tick reuses it iff pendingGen == searchGen.
  searchGen bumps on every geometry/ratio change (pyramidicUpdateRatioCache, allocate,
  create, flush); top-up, output drain, budget change, and volume never bump. */
  int compactMode;
  int pendingPeriod;
  int pendingGen;
  int searchGen;
  /* Rationale: process-failure code for diagnostics; the Pyramidic element is the
  current consumer, but any core user on any platform may read it after a
  failed call. pyramidicProcessStreamInput() resets this to NONE at entry; every return
  0 below it leaves a nonzero code, so a log can name the failing stage (null
  buffers, change, copy, grows) instead of one blind warning. Informational
  only: never read by DSP math, never affects output bits. */
  int lastFailCode;
  /* Incremental decimation ring accounting: absolute paged-input position is
  incremented in pyramidicRemoveInputSamples(); the ring state is reset at
  pyramidicAllocateStreamBuffers(), the flush finish and the slow/fast flip so the
  retained bC/s3 window never crosses an epoch boundary. pyrIncrHead is in
  C-box units over skipNBuf (bC ring) + skip3Buf (s3 ring, offset head*k). */
  uint64_t pyrAbsConsumed;
  int pyrIncrValid;
  int pyrIncrHead;
  uint64_t pyrIncrAbsStart;
};

/* Paged-output commit: account a write into the current page. The write site
has already ensured room (or claimed the run) and wrote at outputBuffer +
outputWriteOff * channels. */
static inline void pyramidicOutputCommit(pyramidicStream stream, int numFrames) {
  stream->outputWriteOff += numFrames;
  stream->outputPageTail->fill = stream->outputWriteOff;
  stream->numOutputSamples += numFrames;
}

/* Rationale: shared inline output-page recycle helper used across output readers
and head-unlink paths. */
static inline __attribute__((always_inline)) void pyramidicOutputPageRecycle(
    pyramidicStream stream, struct pyramidicOutputPage *p) {
  p->next = stream->outputPageFree;
  stream->outputPageFree = p;
  p->fill = 0;
  p->readOff = 0;
}

static inline __attribute__((always_inline)) void pyramidicOutputPageUnlinkHead(
    pyramidicStream stream, struct pyramidicOutputPage *p) {
  stream->outputPageHead = p->next;
  if (stream->outputPageHead == NULL) stream->outputPageTail = NULL;
  stream->outputPageCount--;
  pyramidicOutputPageRecycle(stream, p);
  if (stream->outputPageCount == 0) stream->outputWriteOff = 0;
}

/* Process-failure codes for lastFailCode (see the field above). 0 = no failure.
PRESIZE_OUT is reserved: no core stage sets it, but the element maps it. */
#define PYRAMIDIC_FAIL_NONE 0
#define PYRAMIDIC_FAIL_NULL_BUFS 1
#define PYRAMIDIC_FAIL_PRESIZE_OUT 2
#define PYRAMIDIC_FAIL_CHANGE_MONO 3
#define PYRAMIDIC_FAIL_CHANGE_STEREO 4
#define PYRAMIDIC_FAIL_COPY_OUT 5
#define PYRAMIDIC_FAIL_GROW_OUT 6
#define PYRAMIDIC_FAIL_GROW_IN 7

/* Input sample accounting hook, called whenever new frames enter the input
queue (the core feed and the zero-copy commit path). Updates numInputSamples
only, without temporal tracking. */
void pyramidicUpdateNumInputSamples(pyramidicStream stream, int numSamples);

/* Return the current run's contiguous frames and how many remain; the cursor is
not advanced. Inlined across all TUs to eliminate cross-TU call overhead. */
static inline __attribute__((always_inline)) const short *pyramidicInputPagesPeek(
    pyramidicInputRun *run, int *frames) {
  *frames = run->left;
  return run->ptr;
}

/* Zero-copy input feed: a direct feeder writes source frames straight into
the core's tail page, then commits them. The Pyramidic element is the current
user (decoder ring). Declared here as well as in pyramidic_shared.h because the
element includes only this header; both declarations are compatible. */
int pyramidicInputPagesEnsureCapacity(pyramidicStream stream, int needFrames);
int pyramidicInputPagesWriteView(pyramidicStream stream, int maxFrames, short** ptr,
                             int* frames);
int pyramidicInputPagesCommit(pyramidicStream stream, int frames);

/* pyramidicInputCapacity, pyramidicInputBacklog, pyramidicFeedShortToStream,
and pyramidicProcessStream are declared in pyramidic.h (included above). */

/* Rationale: auto policy is stereo + rate > 48000. Build overrides:
-DPYRAMIDIC_FORCE_COMPACT forces compact on; -DPYRAMIDIC_FORCE_NON_COMPACT
forces the non-compact path (compact off). Defining both is a compile error.
No Kconfig dependency in-core. */
static inline int pyramidicIsCompactMode(const struct pyramidicStreamStruct *st) {
#if defined(PYRAMIDIC_FORCE_COMPACT) && defined(PYRAMIDIC_FORCE_NON_COMPACT)
#error "define at most one of PYRAMIDIC_FORCE_COMPACT / PYRAMIDIC_FORCE_NON_COMPACT"
#elif defined(PYRAMIDIC_FORCE_COMPACT)
  (void)st;
  return 1;
#elif defined(PYRAMIDIC_FORCE_NON_COMPACT)
  (void)st;
  return 0;
#else
  return (st->numChannels == 2 && st->sampleRate > 48000);
#endif
}

/* Rationale: conservative per-frame output upper bound. Must be >= the
handler's actual emit, never less. Over-estimate only costs an extra defer, or
a one-frame overshoot in a sub-frame cap; it can never cause data loss.
Under-estimate would let the defer admit a frame larger than the budget.
Bulk and unity are handled by the caller, not here. Kept inlined inside cold
callers so aggressive inlining does not outline .text.unlikely into hot
.flash.text. */
static inline __attribute__((always_inline)) int pyramidicCompactFrameBound(const struct pyramidicStreamStruct *st, int period) {
  int S = st->effectiveSpeedQ15;
  int U = 32768;
  if (S == U) return 0;
  if (S < U) {
    if (S <= 16384) {
      int insertDen = 32768 - S;
      /* Rationale: int32_t mirror of the slowdown branch — same bound as
      the handler: insertNum <= 7692*16384+32768 ~= 126M < INT_MAX at the
      maximum supported rate, so the divide is 32-bit hardware, not __divdi3. */
      int32_t insertNum = (int32_t)((int64_t)period * S + st->slowInsertResidue);
      int Ns = insertDen > 0 ? (int)(insertNum / insertDen) : period;
      return period + Ns;
    }
    return 2 * period;
  }
  if (PYRAMIDIC_IS_GE2X_HANDLING(S)) {
    /* Read-only mirror of the handler's ratio carry: the bound must include the
    rare extra sample but must not consume the accumulator. The zero guard covers
    a stream before the first ratio setup. */
    uint64_t prod = (uint64_t)(uint32_t)period * st->skipRatioQ16
                  + st->skipFractionQ16;
    uint64_t comp = (uint64_t)(uint32_t)period * st->skipRatioRem
                  + st->skipCompAcc;
    /* 65536 Q16 units is one emitted sample. */
    if (st->skipCompThreshold != 0 && comp >= st->skipCompThreshold) {
      prod += 65536;
    }
    int desiredN = (int)(prod >> 16);
    /* Compact emit bound slack: coarse advance lattice C on unified PYRAMID
    (>=22.05 kHz), else gridSnapSkip. Covers the largest single advance overshoot. */
    int snapSlack = PYRAMIDIC_IS_PYRAMID_RATE(st->sampleRate)
        ? pyramidicCoarseSkip(st->sampleRate)
        : st->gridSnapSkip;
    return desiredN + snapSlack;
  }
  return period + st->gridSnapSkip;
}

/* Read-only flush expectation: expected output after the remaining input
drains, same formula as pyramidicFlushStream's truncation, no mutation. The caller
feeds zero chunks until this count is produced. */
int pyramidicFlushExpectedSamples(pyramidicStream stream);
/* Finish helper for the pull flush: truncate to pendingTarget (if over), then
reset input, residues, and the ring like the one-shot driver's tail. No
silence growth here: the caller already fed the pipeline. */
int pyramidicCompactFlushFinish(pyramidicStream stream, int pendingTarget);

/* Half-cosine / Hanning crossfade LUT (pyramidic_hanning_lut.c): Q15 amplitude
values (0..32768). The table holds 256 points (t=0..255) plus a 257th guard
entry at [256] = 0 for safe branchless linear interpolation (lut[idx] and
lut[idx + 1]) during the OLA crossfade. Declared non-const so the linker
places it in RAM (.data / DRAM) on all platforms, avoiding flash cache misses
in the time-critical crossfade loops. */
extern uint16_t hanning_lut_256[257];

/* Shared 16-bit rounded Hanning LUT interpolation (unifies stereo and mono OLA
onto one bias-free helper). Max |w1 - w0| in hanning_lut_256 is 201, so
(-201) * 65535 = -13.17M (>160x safety margin inside signed int32_t). */
static inline __attribute__((always_inline)) int pyramidicHanningWeight(uint32_t phase) {
  int idx = (int)(phase >> 16);
  int w0 = hanning_lut_256[idx];
  int w1 = hanning_lut_256[idx + 1];
  return w0 + (((w1 - w0) * (int)(phase & 0xFFFFu) + 32768) >> 16);
}

#endif /* PYRAMIDIC_INTERNAL_H */

/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef PYRAMIDIC_H
#define PYRAMIDIC_H

#ifndef PYRAMIDIC_VERSION
#define PYRAMIDIC_VERSION "1.0.0"
#endif

/**
 * @file pyramidic.h
 * @brief Public C/C++ API for the Pyramidic audio time-stretching core.
 *
 * Units:
 * - All audio counts (numSamples, maxSamples, return counts, capacity, backlog,
 *   and available samples) are in audio *frames* (one 16-bit sample per channel:
 *   1 short for mono, 2 interleaved shorts for stereo).
 *
 * Concurrency:
 * - Calls on the same pyramidicStream are not thread-safe; serialize access per
 *   stream instance. Independent streams may run concurrently.
 *
 * Memory & error handling:
 * - Allocation failure during creation returns NULL (no partial stream leaks).
 * - If internal buffers are invalidated by an allocation failure, processing,
 *   feeding, writing, and flushing return 0; destroy and recreate the stream.
 * - Pyramidic 1.0.0 is time-stretching only: pitch is clamped to unity (1.0x).
 */

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque handle to a Pyramidic stream instance. */
struct pyramidicStreamStruct;
typedef struct pyramidicStreamStruct *pyramidicStream;

/**
 * @brief Return the minimum supported playback speed (0.1x floor).
 * @return Minimum speed multiplier.
 */
float pyramidicGetMinSpeed(void);

/**
 * @brief Return the maximum supported playback speed (64.0x cap).
 * @return Maximum speed multiplier.
 */
float pyramidicGetMaxSpeed(void);

/**
 * @brief Allocate and initialize a new Pyramidic stream.
 * @param sampleRate Sample rate in Hz (clamped to [1000, 500000]).
 * @param numChannels Channel count: 1 (mono) or 2 (stereo).
 * @return New stream handle, or NULL on invalid channel count or allocation
 *         failure.
 */
pyramidicStream pyramidicCreateStream(int sampleRate, int numChannels);

/**
 * @brief Destroy a stream and release all associated memory.
 * @param stream Stream handle (NULL is safely ignored).
 */
void pyramidicDestroyStream(pyramidicStream stream);

/**
 * @brief Queue interleaved 16-bit PCM frames and run DSP processing passes.
 *
 * Convenience all-in-one entry over pyramidicFeedShortToStream() and
 * pyramidicProcessStream(). A zero-length write runs one processing pass.
 *
 * @param stream Valid stream handle.
 * @param samples Interleaved 16-bit PCM input frames (may be NULL if
 *                numSamples == 0).
 * @param numSamples Number of input frames to feed (0 runs one process pass).
 * @return 1 on success, 0 on invalid stream, allocation failure, or no progress
 *         after draining.
 */
int pyramidicWriteShortToStream(pyramidicStream stream, const short *samples,
                                int numSamples);

/**
 * @brief Read processed interleaved 16-bit PCM frames from the output queue.
 * @param stream Valid stream handle.
 * @param samples Destination buffer for up to maxSamples frames.
 * @param maxSamples Maximum number of frames to read.
 * @return Number of frames delivered (0 on invalid arguments or empty queue).
 */
int pyramidicReadShortFromStream(pyramidicStream stream, short *samples,
                                 int maxSamples);

/**
 * @brief Flush remaining buffered input at end-of-stream.
 *
 * Pads internal history with silence, runs processing until drained, trims
 * output to the exact expected deliverable frame count, and resets pipeline
 * state so the stream may be reused.
 *
 * @param stream Valid stream handle.
 * @return 1 on success, 0 on invalid stream or failure.
 */
int pyramidicFlushStream(pyramidicStream stream);

/**
 * @brief Return the number of processed output frames ready to read.
 * @param stream Valid non-NULL stream handle.
 * @return Pending output frames in the output queue.
 */
int pyramidicSamplesAvailable(pyramidicStream stream);

/**
 * @brief Return the logical input queue capacity in frames.
 *
 * Fixed at stream creation. For manual feed/process scheduling, bound each
 * pyramidicFeedShortToStream() call to
 * pyramidicInputCapacity(stream) - pyramidicInputBacklog(stream).
 *
 * @param stream Stream handle.
 * @return Capacity in frames, or 0 if stream is NULL or buffers are invalid.
 */
int pyramidicInputCapacity(pyramidicStream stream);

/**
 * @brief Return the number of unconsumed input frames queued for processing.
 * @param stream Stream handle.
 * @return Queued input frames, or 0 if stream is NULL.
 */
int pyramidicInputBacklog(pyramidicStream stream);

/**
 * @brief Append interleaved 16-bit PCM frames without running DSP processing.
 *
 * Manual feed half of the feed/process split. The input ring never grows
 * mid-stream; numSamples must not exceed
 * pyramidicInputCapacity(stream) - pyramidicInputBacklog(stream).
 *
 * @param stream Valid stream handle.
 * @param samples Interleaved 16-bit PCM input frames.
 * @param numSamples Number of frames to append (0 returns 1 immediately).
 * @return 1 on success, 0 on invalid stream, over-capacity append, or
 *         allocation failure.
 */
int pyramidicFeedShortToStream(pyramidicStream stream, const short *samples,
                               int numSamples);

/**
 * @brief Run one DSP processing pass over the queued input frames.
 *
 * Manual process half of the feed/process split.
 *
 * @param stream Valid stream handle.
 * @return 1 on success, 0 on invalid stream or processing/allocation failure.
 */
int pyramidicProcessStream(pyramidicStream stream);

/**
 * @brief Get playback speed in Q15 fixed-point (32768 = 1.0x).
 * @param stream Valid non-NULL stream handle.
 * @return Current speed setting in Q15.
 */
int pyramidicGetSpeedQ15(pyramidicStream stream);

/**
 * @brief Set playback speed in Q15 fixed-point (32768 = 1.0x).
 *
 * Clamped to [pyramidicGetMinSpeed(), pyramidicGetMaxSpeed()]. Refreshes the
 * ratio cache and resets fractional copy/insert accumulators.
 *
 * @param stream Valid non-NULL stream handle.
 * @param speedQ15 Requested speed in Q15.
 */
void pyramidicSetSpeedQ15(pyramidicStream stream, int speedQ15);

/**
 * @brief Get pitch setting in Q8 fixed-point (256 = 1.0x).
 * @param stream Valid non-NULL stream handle.
 * @return Current pitch setting in Q8 (always 256 in v1).
 */
int pyramidicGetPitchQ8(pyramidicStream stream);

/**
 * @brief Set pitch setting in Q8 fixed-point (256 = 1.0x).
 *
 * Pyramidic 1.0.0 does not perform pitch shifting; any request is clamped to
 * unity (256). The ratio cache refresh and fractional accumulator reset still
 * execute.
 *
 * @param stream Valid non-NULL stream handle.
 * @param pitchQ8 Requested pitch in Q8 (ignored in v1).
 */
void pyramidicSetPitchQ8(pyramidicStream stream, int pitchQ8);

/**
 * @brief Get output volume gain in Q15 fixed-point (32768 = 1.0x).
 * @param stream Valid non-NULL stream handle.
 * @return Stored volume setting in Q15.
 */
int pyramidicGetVolumeQ15(pyramidicStream stream);

/**
 * @brief Set output volume gain in Q15 fixed-point (32768 = 1.0x).
 *
 * Stored across the full API range [0.01x, 100.0x]. The internal Q12 gain path
 * saturates silently above 16.0x.
 *
 * @param stream Valid non-NULL stream handle.
 * @param volumeQ15 Requested volume gain in Q15.
 */
void pyramidicSetVolumeQ15(pyramidicStream stream, int volumeQ15);

/**
 * @brief Set quality mode (no-op in Pyramidic 1.0.0; normalized to 0 or 1).
 * @param stream Valid non-NULL stream handle.
 * @param quality Quality flag (0 default, nonzero stored as 1).
 */
void pyramidicSetQuality(pyramidicStream stream, int quality);

/* Float bridges (zero-cost inline wrappers over the Q15/Q8 accessors). */
static inline float pyramidicGetSpeed(pyramidicStream stream) {
  return (float)pyramidicGetSpeedQ15(stream) / 32768.0f;
}

static inline void pyramidicSetSpeed(pyramidicStream stream, float speed) {
  pyramidicSetSpeedQ15(stream, (int)(speed * 32768.0f + 0.5f));
}

static inline float pyramidicGetPitch(pyramidicStream stream) {
  return (float)pyramidicGetPitchQ8(stream) / 256.0f;
}

static inline void pyramidicSetPitch(pyramidicStream stream, float pitch) {
  pyramidicSetPitchQ8(stream, (int)(pitch * 256.0f + 0.5f));
}

static inline float pyramidicGetVolume(pyramidicStream stream) {
  return (float)pyramidicGetVolumeQ15(stream) / 32768.0f;
}

static inline void pyramidicSetVolume(pyramidicStream stream, float volume) {
  pyramidicSetVolumeQ15(stream, (int)(volume * 32768.0f + 0.5f));
}

#ifdef __cplusplus
}
#endif

#endif /* PYRAMIDIC_H */

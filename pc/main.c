/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* This file was written by Bill Cox in 2010, and is licensed under the Apache
   2.0 license.

   This file is meant as a simple example for how to use the Pyramidic stream API.
   It is also a useful utility on its own, which can speed up or slow down wav
   files, change pitch, and scale volume.

   Pyramidic modification: this derived CLI exposes the v1 time-stretch surface.
   Pitch is clamped to 1.0; the resampler, chord-pitch, and quality options are
   documented stubs. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pyramidic.h"
#include "wave.h"

#define BUFFER_SIZE 2048

static void runPyramidic(char* inFileName, char* outFileName, float speed,
                     float pitch, float volume, int quality) {
  waveFile inFile, outFile = NULL;
  pyramidicStream stream;
  short inBuffer[BUFFER_SIZE], outBuffer[BUFFER_SIZE];
  int sampleRate, numChannels, samplesRead, samplesWritten;

  inFile = openInputWaveFile(inFileName, &sampleRate, &numChannels);
  if (inFile == NULL) {
    fprintf(stderr, "Unable to read wave file %s\n", inFileName);
    exit(1);
  }
  outFile = openOutputWaveFile(outFileName, sampleRate, numChannels);
  if (outFile == NULL) {
    closeWaveFile(inFile);
    fprintf(stderr, "Unable to open wave file %s for writing\n", outFileName);
    exit(1);
  }
  stream = pyramidicCreateStream(sampleRate, numChannels);
  if (stream == NULL) {
    closeWaveFile(inFile);
    closeWaveFile(outFile);
    fprintf(stderr, "Unable to create stream (sample rate %d, channels %d)\n",
            sampleRate, numChannels);
    exit(1);
  }
  pyramidicSetSpeed(stream, speed);
  pyramidicSetPitch(stream, pitch);
  pyramidicSetVolume(stream, volume);
  /* Chord pitch is not exposed in v1. */
  pyramidicSetQuality(stream, quality);
  do {
    samplesRead = readFromWaveFile(inFile, inBuffer, BUFFER_SIZE / numChannels);
    if (samplesRead == 0) {
      if (!pyramidicFlushStream(stream)) {
        fprintf(stderr, "Failed to flush stream\n");
        pyramidicDestroyStream(stream);
        closeWaveFile(inFile);
        closeWaveFile(outFile);
        exit(1);
      }
    } else if (!pyramidicWriteShortToStream(stream, inBuffer, samplesRead)) {
      fprintf(stderr, "Failed to process audio frames\n");
      pyramidicDestroyStream(stream);
      closeWaveFile(inFile);
      closeWaveFile(outFile);
      exit(1);
    }
    do {
      samplesWritten = pyramidicReadShortFromStream(stream, outBuffer,
                                                BUFFER_SIZE / numChannels);
      if (samplesWritten > 0) {
        writeToWaveFile(outFile, outBuffer, samplesWritten);
      }
    } while (samplesWritten > 0);
  } while (samplesRead > 0);
  pyramidicDestroyStream(stream);
  closeWaveFile(inFile);
  closeWaveFile(outFile);
}

static void usage(void) {
  fprintf(
      stderr,
      "Usage: pyramidic [OPTION]... infile outfile\n"
      "    -c         -- Not supported in Pyramidic v1 (chord pitch not implemented in v1).\n"
      "    -o rate    -- Not supported in Pyramidic v1 (resampler not implemented in v1).\n"
      "    -p pitch   -- Set pitch scaling factor (clamped to 1.0 in v1).\n"
      "    -q         -- Not supported in Pyramidic v1 (quality is a no-op).\n"
      "    -r rate    -- Not supported in Pyramidic v1 (resampler not implemented in v1).\n"
      "    -s speed   -- Set speed up factor.  1.5 means 1.5× faster.\n"
      "    -v volume  -- Scale volume by a constant factor.\n");
  exit(1);
}

int main(int argc, char** argv) {
  char* inFileName;
  char* outFileName;
  float speed = 1.0f;
  float pitch = 1.0f;
  float volume = 1.0f;
  int quality = 0;
  int xArg = 1;

  while (xArg < argc && *(argv[xArg]) == '-') {
    if (!strcmp(argv[xArg], "-c")) {
      fprintf(stderr, "pyramidic: -c (chord pitch) is not supported in v1; ignoring\n");
    } else if (!strcmp(argv[xArg], "-o")) {
      xArg++;
      if (xArg < argc) {
        fprintf(stderr, "pyramidic: -o (output sample-rate override) is not supported in v1; ignoring %s\n",
                argv[xArg]);
      }
    } else if (!strcmp(argv[xArg], "-p")) {
      xArg++;
      if (xArg < argc) {
        pitch = atof(argv[xArg]);
        if (pitch != 1.0f) {
          fprintf(stderr, "pyramidic: -p %.2f clamped to 1.0 (time-stretching only)\n",
                  pitch);
          pitch = 1.0f;
        }
        printf("Setting pitch to %0.2fX\n", pitch);
      }
    } else if (!strcmp(argv[xArg], "-q")) {
      fprintf(stderr, "pyramidic: -q (quality) has no effect in v1; ignoring\n");
    } else if (!strcmp(argv[xArg], "-r")) {
      xArg++;
      if (xArg < argc) {
        fprintf(stderr, "pyramidic: -r (playback rate) is not supported in v1; ignoring %s\n",
                argv[xArg]);
      }
    } else if (!strcmp(argv[xArg], "-s")) {
      xArg++;
      if (xArg < argc) {
        speed = atof(argv[xArg]);
        printf("Setting speed to %0.2fX\n", speed);
      }
    } else if (!strcmp(argv[xArg], "-v")) {
      xArg++;
      if (xArg < argc) {
        volume = atof(argv[xArg]);
        printf("Setting volume to %0.2f\n", volume);
      }
    } else {
      fprintf(stderr, "pyramidic: unknown option %s\n", argv[xArg]);
      usage();
    }
    xArg++;
  }
  if (argc - xArg != 2) {
    usage();
  }
  inFileName = argv[xArg];
  outFileName = argv[xArg + 1];
  runPyramidic(inFileName, outFileName, speed, pitch, volume, quality);
  return 0;
}

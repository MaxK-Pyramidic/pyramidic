/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef MICROAPP_AUDIO_BOARD_H
#define MICROAPP_AUDIO_BOARD_H

#include "audio_hal.h"
#include "board_def.h"
#include "board_pins_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int unused;
} board_handle_t;

#ifndef BOARD_PA_GAIN
#define BOARD_PA_GAIN (0)
#endif

static inline board_handle_t *audio_board_init(void)
{
    return 0;
}

static inline audio_hal_handle_t audio_board_codec_init(void)
{
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif

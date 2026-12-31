/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef PCM5102_I2S_STREAM_H
#define PCM5102_I2S_STREAM_H

#include "audio_element.h"
#include "audio_common.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2s.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief PCM5102 I2S stream configuration
 */
typedef struct {
    int                    task_prio;          /*!< Task priority */
    int                    task_core;          /*!< Task running in core (0 or 1) */
    int                    task_stack;         /*!< Task stack size */
    int                    out_rb_size;        /*!< Size of output ring buffer */
    int                    stack_in_ext;       /*!< Try to allocate stack in external memory */
    int                    buffer_len;         /*!< Audio element buffer length */
    float                  max_volume_gain;    /*!< Maximum volume gain (1.0 = normal, 2.0 = 2x boost) */
    
    /* PCM5102A control pin */
    gpio_num_t             xsmt_pin;           /*!< Soft mute control pin */
    
    /* I2S configuration */
    gpio_num_t             bclk_pin;           /*!< Bit clock pin */
    gpio_num_t             lrck_pin;           /*!< Left-right clock pin */
    gpio_num_t             dout_pin;           /*!< Data output pin */
    int                    sample_rate;        /*!< Sample rate in Hz */
    int                    channels;           /*!< 1 = mono, 2 = stereo */
    i2s_port_t             i2s_port;           /*!< I2S port number */
} pcm5102_i2s_stream_cfg_t;

/* Default configuration.
 * Rationale: pins default to the board shim's values at call time (the app
 * overwrites bclk/lrck/dout from get_i2s_pins()); the app defaults XSMT to
 * GPIO 13 for the shared DAC wiring, and -1 opts out so a board with no DAC
 * or a tied-high XSMT works without a GPIO claim. */
#define PCM5102_I2S_STREAM_CFG_DEFAULT() {             \
    .task_prio            = 5,                         \
    .task_core            = 0,                         \
    .task_stack           = 3072,                      \
    .out_rb_size          = 8 * 1024,                  \
    .stack_in_ext         = false,                     \
    .buffer_len           = 8192,                      \
    .max_volume_gain      = 2.0f,                      \
    .xsmt_pin             = GPIO_NUM_NC,               \
    .bclk_pin             = GPIO_NUM_NC,               \
    .lrck_pin             = GPIO_NUM_NC,               \
    .dout_pin             = GPIO_NUM_NC,               \
    .sample_rate          = 44100,                     \
    .channels             = 2,                         \
    .i2s_port             = I2S_NUM_0,                 \
}

/**
 * @brief      Initialize PCM5102 I2S stream
 *
 * @param      config  The configuration
 *
 * @return     The audio element handle
 */
audio_element_handle_t pcm5102_i2s_stream_init(pcm5102_i2s_stream_cfg_t *config);

/**
 * @brief      Set volume level
 *
 * @param[in]  el      The audio element handle
 * @param[in]  volume  Volume level (0.0 to max_gain)
 *
 * @return     ESP_OK on success, ESP_FAIL on error
 */
esp_err_t pcm5102_i2s_stream_set_volume(audio_element_handle_t el, float volume);

/**
 * @brief      Get volume level
 *
 * @param[in]  el      The audio element handle
 *
 * @return     Volume level (0.0 to max_gain)
 */
float pcm5102_i2s_stream_get_volume(audio_element_handle_t el);

/**
 * @brief      Set maximum volume gain
 *
 * @param[in]  el          The audio element handle
 * @param[in]  max_gain    Maximum gain limit (1.0 to 10.0)
 *
 * @return     ESP_OK on success, ESP_FAIL on error
 */
esp_err_t pcm5102_i2s_stream_set_max_gain(audio_element_handle_t el, float max_gain);

/**
 * @brief      Get maximum volume gain
 *
 * @param[in]  el      The audio element handle
 *
 * @return     Maximum gain limit
 */
float pcm5102_i2s_stream_get_max_gain(audio_element_handle_t el);

#ifdef __cplusplus
}
#endif

#endif

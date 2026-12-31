/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/ringbuf.h"
#include "esp_log.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2s.h"
#include "audio_element.h"
#include "audio_common.h"
#include "audio_mem.h"
#include "pcm5102_i2s_stream.h"

static const char *TAG = "PCM5102_I2S";

typedef struct {
    audio_element_handle_t audio_element;
    bool                   is_open;
    int                    write_timeout_ms;
    
    /* PCM5102 control pin */
    gpio_num_t             xsmt_pin;
    
    /* I2S configuration */
    gpio_num_t             bclk_pin;
    gpio_num_t             lrck_pin;
    gpio_num_t             dout_pin;
    int                    sample_rate;
    int                    channels;
    i2s_port_t             i2s_port;
    
    /* Volume control */
    float                  volume;          /* Current volume (0.0 to max_volume_gain) */
    float                  max_volume_gain; // Maximum allowed gain
} pcm5102_i2s_stream_t;

static void apply_volume_to_buffer(char *buffer, int len, float volume) {
    if (volume == 1.0f) return;
    
    int16_t *samples = (int16_t *)buffer;
    int sample_count = len / sizeof(int16_t);
    
    for (int i = 0; i < sample_count; i++) {
        int32_t scaled_sample = (int32_t)(samples[i] * volume);
        
        /* Clamp to 16-bit range to prevent distortion */
        if (scaled_sample > 32767) scaled_sample = 32767;
        if (scaled_sample < -32768) scaled_sample = -32768;
        
        samples[i] = (int16_t)scaled_sample;
    }
}

static esp_err_t pcm5102_init_control_pins(pcm5102_i2s_stream_t *stream) {
    esp_err_t ret;
    
    /* Rationale: XSMT is optional. The app defaults it to GPIO 13 for the
    default PCM5102A wiring (ESP32-C3: GPIO 10); -1 leaves the line untouched so a board with no
    DAC (or XSMT tied high) needs no GPIO and cannot conflict. */
    if (stream->xsmt_pin < 0) {
        ESP_LOGI(TAG, "XSMT unused (no DAC required)");
        return ESP_OK;
    }
    
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << stream->xsmt_pin),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    
    ret = gpio_config(&io_conf);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure PCM5102 control pins: %s", esp_err_to_name(ret));
        return ret;
    }
    
    gpio_set_level(stream->xsmt_pin, 1);
    
    ESP_LOGI(TAG, "PCM5102A MUTE pin set: XSMT=%d (UNMUTED)",
             stream->xsmt_pin);
    
    return ESP_OK;
}

static esp_err_t pcm5102_init_i2s(pcm5102_i2s_stream_t *stream) {
    esp_err_t ret;
    
    /* Rationale: the slot mode must match the stream. A stereo-clocked drain
    cannot be paced by a mono feed (and vice versa), so mono uses ONLY_LEFT
    with a mono channel count, stereo keeps RIGHT_LEFT. */
    i2s_config_t i2s_config = {
        .mode = I2S_MODE_MASTER | I2S_MODE_TX,
        .sample_rate = stream->sample_rate,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = stream->channels == 1 ? I2S_CHANNEL_FMT_ONLY_LEFT
                                                : I2S_CHANNEL_FMT_RIGHT_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .dma_buf_count = 8,
        .dma_buf_len = 512,
        .use_apll = false,
        .tx_desc_auto_clear = true,
        .fixed_mclk = 0,
        .mclk_multiple = I2S_MCLK_MULTIPLE_256,
        .bits_per_chan = I2S_BITS_PER_CHAN_16BIT,
    };
    
    i2s_pin_config_t pin_config = {
        .mck_io_num = I2S_PIN_NO_CHANGE,
        .bck_io_num = stream->bclk_pin,
        .ws_io_num = stream->lrck_pin,
        .data_out_num = stream->dout_pin,
        .data_in_num = I2S_PIN_NO_CHANGE
    };
    
    ret = i2s_driver_install(stream->i2s_port, &i2s_config, 0, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install I2S driver: %s", esp_err_to_name(ret));
        return ret;
    }
    
    ret = i2s_set_pin(stream->i2s_port, &pin_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set I2S pins: %s", esp_err_to_name(ret));
        i2s_driver_uninstall(stream->i2s_port);
        return ret;
    }
    
    ret = i2s_set_clk(stream->i2s_port, stream->sample_rate,
                      I2S_BITS_PER_SAMPLE_16BIT,
                      stream->channels == 1 ? I2S_CHANNEL_MONO
                                            : I2S_CHANNEL_STEREO);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set I2S clock: %s", esp_err_to_name(ret));
        i2s_driver_uninstall(stream->i2s_port);
        return ret;
    }
    
    ESP_LOGI(TAG, "I2S initialized: BCLK=%d, LRCK=%d, DOUT=%d, SampleRate=%d, %dch",
             stream->bclk_pin, stream->lrck_pin, stream->dout_pin,
             stream->sample_rate, stream->channels);
    
    return ESP_OK;
}

static esp_err_t _pcm5102_i2s_open(audio_element_handle_t el) {
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    
    if (stream->is_open) {
        return ESP_OK;
    }
    
    ESP_LOGI(TAG, "Opening PCM5102 I2S stream");
    
    esp_err_t ret = pcm5102_init_control_pins(stream);
    if (ret != ESP_OK) {
        return ret;
    }
    
    ret = pcm5102_init_i2s(stream);
    if (ret != ESP_OK) {
        return ret;
    }
    
    stream->is_open = true;
    
    ESP_LOGI(TAG, "PCM5102 I2S stream opened successfully");
    return ESP_OK;
}

static esp_err_t _pcm5102_i2s_close(audio_element_handle_t el) {
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    
    if (!stream || !stream->is_open) {
        return ESP_OK;
    }
    
    ESP_LOGI(TAG, "Closing PCM5102 I2S stream");
    
    i2s_driver_uninstall(stream->i2s_port);
    
    if (stream->xsmt_pin >= 0) {
        gpio_set_level(stream->xsmt_pin, 0); // MUTE
    }
    
    stream->is_open = false;
    
    ESP_LOGI(TAG, "PCM5102 I2S stream closed");
    return ESP_OK;
}

static int _pcm5102_i2s_read(audio_element_handle_t el, char *buffer, int len, TickType_t wait_time, void *ctx) {
    /* Not used for output stream. */
    return 0;
}

static int _pcm5102_i2s_write(audio_element_handle_t el, char *buffer, int len, TickType_t wait_time, void *ctx) {
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    
    if (!stream || !stream->is_open) {
        return 0;
    }
    
    apply_volume_to_buffer(buffer, len, stream->volume);
    
    size_t bytes_written = 0;
    esp_err_t ret = i2s_write(stream->i2s_port, buffer, len, &bytes_written, wait_time);
    
    if (ret == ESP_OK) {
        return bytes_written;
    } else if (ret == ESP_ERR_TIMEOUT) {
        ESP_LOGW(TAG, "I2S write timeout, written: %d", bytes_written);
        return bytes_written;
    } else {
        ESP_LOGE(TAG, "I2S write failed: %s", esp_err_to_name(ret));
        return 0;
    }
}

static int _pcm5102_i2s_process(audio_element_handle_t el, char *in_buffer, int in_len) {
    int r_size = audio_element_input(el, in_buffer, in_len);
    int w_size = 0;
    
    if (r_size > 0) {
        /* Write to I2S; volume is applied in the write function. */
        w_size = _pcm5102_i2s_write(el, in_buffer, r_size, portMAX_DELAY, NULL);
        
        if (w_size > 0) {
            /* Advance the byte position so the pipeline keeps flowing. */
            audio_element_info_t info;
            audio_element_getinfo(el, &info);
            info.byte_pos += w_size;
            audio_element_setinfo(el, &info);
        }
    } else if (r_size == AEL_IO_TIMEOUT) {
        /* On timeout write silence so I2S keeps running. */
        memset(in_buffer, 0, in_len);
        w_size = _pcm5102_i2s_write(el, in_buffer, in_len, portMAX_DELAY, NULL);
        
        if (w_size > 0) {
            audio_element_info_t info;
            audio_element_getinfo(el, &info);
            info.byte_pos += w_size;
            audio_element_setinfo(el, &info);
        }
    } else {
        /* Error or end of stream. */
        w_size = r_size;
    }
    
    return w_size;
}

static esp_err_t _pcm5102_i2s_destroy(audio_element_handle_t el) {
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    
    if (!stream) {
        return ESP_OK;
    }
    
    _pcm5102_i2s_close(el);
    audio_free(stream);
    
    return ESP_OK;
}

audio_element_handle_t pcm5102_i2s_stream_init(pcm5102_i2s_stream_cfg_t *config) {
    if (!config) {
        ESP_LOGE(TAG, "Configuration is NULL");
        return NULL;
    }
    
    pcm5102_i2s_stream_t *stream = audio_calloc(1, sizeof(pcm5102_i2s_stream_t));
    if (!stream) {
        ESP_LOGE(TAG, "Failed to allocate PCM5102 I2S stream");
        return NULL;
    }
    
    stream->xsmt_pin = config->xsmt_pin;
    stream->bclk_pin = config->bclk_pin;
    stream->lrck_pin = config->lrck_pin;
    stream->dout_pin = config->dout_pin;
    stream->sample_rate = config->sample_rate;
    stream->channels = config->channels > 0 ? config->channels : 2;
    stream->i2s_port = config->i2s_port;
    stream->write_timeout_ms = 1000;
    
    stream->max_volume_gain = config->max_volume_gain;
    stream->volume = 1.0f;
    
    if (stream->max_volume_gain < 1.0f) {
        ESP_LOGW(TAG, "Max gain %.2f is too low, setting to 1.0", stream->max_volume_gain);
        stream->max_volume_gain = 1.0f;
    } else if (stream->max_volume_gain > 10.0f) {
        ESP_LOGW(TAG, "Max gain %.2f is too high, setting to 10.0", stream->max_volume_gain);
        stream->max_volume_gain = 10.0f;
    }
    
    audio_element_cfg_t cfg = {
        .open = _pcm5102_i2s_open,
        .close = _pcm5102_i2s_close,
        .read = _pcm5102_i2s_read,
        .write = _pcm5102_i2s_write,
        .process = _pcm5102_i2s_process,
        .destroy = _pcm5102_i2s_destroy,
        .task_stack = config->task_stack,
        .task_prio = config->task_prio,
        .task_core = config->task_core,
        .out_rb_size = config->out_rb_size,
        .buffer_len = config->buffer_len,
        .multi_out_rb_num = 0,
        .tag = "pcm5102",
        .stack_in_ext = config->stack_in_ext,
    };
    
    audio_element_handle_t el = audio_element_init(&cfg);
    if (!el) {
        ESP_LOGE(TAG, "Failed to initialize audio element");
        audio_free(stream);
        return NULL;
    }
    
    stream->audio_element = el;
    audio_element_setdata(el, stream);
    
    /* Set music info for proper pipeline operation. */
    audio_element_set_music_info(el, config->sample_rate, stream->channels, 16);
    
    /* Set the input timeout so the pipeline does not close early. */
    audio_element_set_input_timeout(el, 1000 / portTICK_PERIOD_MS);
    
    ESP_LOGI(TAG, "PCM5102 I2S stream initialized: Volume=%.1f, Max Gain=%.1f", 
             stream->volume, stream->max_volume_gain);
    return el;
}

esp_err_t pcm5102_i2s_stream_set_volume(audio_element_handle_t el, float volume) {
    if (!el) {
        return ESP_ERR_INVALID_ARG;
    }
    
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    if (!stream) {
        return ESP_ERR_INVALID_STATE;
    }
    
    /* Clamp volume to the valid range. */
    if (volume < 0.0f) {
        volume = 0.0f;
    } else if (volume > stream->max_volume_gain) {
        volume = stream->max_volume_gain;
    }
    
    stream->volume = volume;
    ESP_LOGI(TAG, "Volume set to: %.2f (max: %.2f)", volume, stream->max_volume_gain);
    
    return ESP_OK;
}

float pcm5102_i2s_stream_get_volume(audio_element_handle_t el) {
    if (!el) {
        return 0.0f;
    }
    
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    if (!stream) {
        return 0.0f;
    }
    
    return stream->volume;
}

esp_err_t pcm5102_i2s_stream_set_max_gain(audio_element_handle_t el, float max_gain) {
    if (!el) {
        return ESP_ERR_INVALID_ARG;
    }
    
    if (max_gain < 1.0f) {
        ESP_LOGW(TAG, "Max gain %.2f is too low, setting to 1.0", max_gain);
        max_gain = 1.0f;
    } else if (max_gain > 10.0f) {
        ESP_LOGW(TAG, "Max gain %.2f is too high, setting to 10.0", max_gain);
        max_gain = 10.0f;
    }
    
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    if (!stream) {
        return ESP_ERR_INVALID_STATE;
    }
    
    stream->max_volume_gain = max_gain;
    
    if (stream->volume > max_gain) {
        stream->volume = max_gain;
        ESP_LOGI(TAG, "Volume clamped to new max: %.2f", max_gain);
    }
    
    ESP_LOGI(TAG, "Max gain set to: %.2f", max_gain);
    return ESP_OK;
}

float pcm5102_i2s_stream_get_max_gain(audio_element_handle_t el) {
    if (!el) {
        return 0.0f;
    }
    
    pcm5102_i2s_stream_t *stream = (pcm5102_i2s_stream_t *)audio_element_getdata(el);
    if (!stream) {
        return 0.0f;
    }
    
    return stream->max_volume_gain;
}

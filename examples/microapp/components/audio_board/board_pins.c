/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Pin map for the default PCM5102A wiring: BCLK 17 / LRCK 18 / DOUT 19 on
 * classic ESP32, ESP32-S3 and ESP32-C6. ESP32-S2 keeps the conflict-free
 * 18/17/16 default because its GPIO19/20 are USB D+/D-. ESP32-C3 uses 4/5/6:
 * GPIO12-17 are its SPI-flash pads (17 is SPIQ) and 18/19 are USB. The
 * product console is UART, so the S3 USB D- pin (GPIO19) is free. */
#include "board_pins_config.h"

#include <stdint.h>

#if defined(CONFIG_IDF_TARGET_ESP32)
#define MICROAPP_I2S_BCLK 17
#define MICROAPP_I2S_LRCK 18
#define MICROAPP_I2S_DOUT 19
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
#define MICROAPP_I2S_BCLK 18
#define MICROAPP_I2S_LRCK 17
#define MICROAPP_I2S_DOUT 16
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#define MICROAPP_I2S_BCLK 17
#define MICROAPP_I2S_LRCK 18
#define MICROAPP_I2S_DOUT 19
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#define MICROAPP_I2S_BCLK 4
#define MICROAPP_I2S_LRCK 5
#define MICROAPP_I2S_DOUT 6
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
#define MICROAPP_I2S_BCLK 17
#define MICROAPP_I2S_LRCK 18
#define MICROAPP_I2S_DOUT 19
#else
#error "Unsupported target for micro-app pin shim"
#endif

esp_err_t get_i2c_pins(i2c_port_t port, i2c_config_t *config)
{
    (void)port;
    (void)config;
    return ESP_FAIL;
}

esp_err_t get_i2s_pins(int port, board_i2s_pin_t *config)
{
    (void)port;
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    config->mck_io_num = -1;
    config->bck_io_num = MICROAPP_I2S_BCLK;
    config->ws_io_num = MICROAPP_I2S_LRCK;
    config->data_out_num = MICROAPP_I2S_DOUT;
    config->data_in_num = -1;
    return ESP_OK;
}

esp_err_t get_spi_pins(spi_bus_config_t *spi_config,
                       spi_device_interface_config_t *spi_device_config)
{
    (void)spi_config;
    (void)spi_device_config;
    return ESP_FAIL;
}

int8_t get_sdcard_intr_gpio(void) { return -1; }
int8_t get_sdcard_open_file_num_max(void) { return 5; }
int8_t get_sdcard_power_ctrl_gpio(void) { return -1; }
int8_t get_auxin_detect_gpio(void) { return -1; }
int8_t get_headphone_detect_gpio(void) { return -1; }
int8_t get_pa_enable_gpio(void) { return -1; }
int8_t get_adc_detect_gpio(void) { return -1; }
int8_t get_es7243_mclk_gpio(void) { return -1; }
int8_t get_input_rec_id(void) { return -1; }
int8_t get_input_mode_id(void) { return -1; }
int8_t get_input_set_id(void) { return -1; }
int8_t get_input_play_id(void) { return -1; }
int8_t get_input_volup_id(void) { return -1; }
int8_t get_input_voldown_id(void) { return -1; }
int8_t get_reset_codec_gpio(void) { return -1; }
int8_t get_reset_board_gpio(void) { return -1; }
int8_t get_green_led_gpio(void) { return -1; }
int8_t get_blue_led_gpio(void) { return -1; }

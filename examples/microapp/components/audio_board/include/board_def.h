/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
#ifndef MICROAPP_BOARD_DEF_H
#define MICROAPP_BOARD_DEF_H

/* Rationale: public ADF's esp_peripherals/sdcard compiles the SD pin macros
 * even when no SD card is used. The app has no SD hardware; all pins are -1. */
#define ESP_SD_PIN_CMD  -1
#define ESP_SD_PIN_CLK  -1
#define ESP_SD_PIN_D0   -1
#define ESP_SD_PIN_D1   -1
#define ESP_SD_PIN_D2   -1
#define ESP_SD_PIN_D3   -1
#define ESP_SD_PIN_D4   -1
#define ESP_SD_PIN_D5   -1
#define ESP_SD_PIN_D6   -1
#define ESP_SD_PIN_D7   -1
#define ESP_SD_PIN_CD   -1
#define ESP_SD_PIN_WP   -1

#endif

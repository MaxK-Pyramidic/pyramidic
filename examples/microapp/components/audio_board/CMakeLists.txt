# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
# App-local audio_board shim.
# Rationale: CONFIG_AUDIO_BOARD_CUSTOM leaves ADF's audio_board without sources
# or board.h. This component supplies only the pin contract the public
# audio_stream/display_service components compile against. It is not a board
# driver: no codec, no GPIO init, no hardware dependency.
idf_component_register(
    SRCS "board_pins.c"
    INCLUDE_DIRS "." "include"
    REQUIRES audio_hal driver
)

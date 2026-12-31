# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
idf_component_register(SRCS "pcm5102_i2s_stream.c"
                      INCLUDE_DIRS "."
                      PRIV_REQUIRES audio_pipeline driver)

# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
# Pyramidic bench component (publication)
# Rationale: the portable core (pyramidic_bench.c) is host-buildable; the ESP-only
# pipeline/PMU adapter is a separate translation unit so a host build compiles
# the same measurement logic without stubs leaking into the firmware.
set(priv_reqs audio_pipeline esp_timer esp_hw_support)
if(IDF_TARGET STREQUAL "esp32" OR IDF_TARGET STREQUAL "esp32s2" OR
   IDF_TARGET STREQUAL "esp32s3")
    list(APPEND priv_reqs perfmon)
endif()

idf_component_register(
    SRCS "pyramidic_bench.c" "pyramidic_bench_esp.c"
    INCLUDE_DIRS "."
    REQUIRES pyramidic
    PRIV_REQUIRES ${priv_reqs}
)

target_compile_options(${COMPONENT_LIB} PRIVATE "-O3" "-fstrict-aliasing")

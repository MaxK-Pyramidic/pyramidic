# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
# Pyramidic component (publication)
# Rationale: the component ships one flat core source set (no fallback layer).
# Rationale: the core is split by job —
# pyramidic_entry.c (API entry + wrappers), pyramidic_orchestrator.c (unified
# per-frame PSOLA orchestration), pyramidic_ola.c (Hanning overlap-add kernels),
# pyramidic_state.c (ratio cache/setters/accounting),
# pyramidic_input_pages.c, pyramidic_output_pages.c, and pyramidic_alloc.c
# (cold stream lifecycle).
# Rationale: the pitch engine lives in pyramidic_pitch.c (entry/dispatcher);
# pyramidic_entry.c keeps the public API and wrappers.
# Rationale: the EOF flush family lives in pyramidic_flush.c; pyramidic_entry.c
# keeps the public API and wrappers.
# Rationale: the pitch engine is four TUs — entry/shared, pyramid, refine,
# generic.
# Rationale: the decimation ring fills live in pyramidic_decimate.c, one
# job-over-channel TU after the pitch family.
set(SOURCES
    "pyramidic_element.c"
    "pyramidic_hanning_lut.c"
    "pyramidic_entry.c"
    "pyramidic_pitch.c"
    "pyramidic_pitch_pyramid.c"
    "pyramidic_pitch_refine.c"
    "pyramidic_pitch_generic.c"
    "pyramidic_decimate.c"
    "pyramidic_orchestrator.c"
    "pyramidic_ola.c"
    "pyramidic_state.c"
    "pyramidic_input_pages.c"
    "pyramidic_output_pages.c"
    "pyramidic_flush.c"
    "pyramidic_alloc.c"
)

idf_component_register(SRCS "${SOURCES}"
                    INCLUDE_DIRS "."
                    REQUIRES audio_pipeline)

# Rationale: DSP kernels need -O3.
target_compile_options(${COMPONENT_LIB} PRIVATE
    "-O3"
    "-fstrict-aliasing"
)

# Rationale: force the pitch translation unit into the
# link. In the ESP-IDF static-archive build the element TU references the
# pitch entry only indirectly; the -u option makes the symbol undefined up
# front so the archive pulls the pitch TU into the link instead of leaving
# it unextracted.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,pyramidicFindPitchPeriod")

# Rationale: on Xtensa targets the cold-code literals must precede the cold
# code (pyramidic_cold.ld orders .flash.text.cold.literal before
# .flash.text.cold). RISC-V targets (ESP32-C3/C6) do not use this ordering and
# build without it.
if(IDF_TARGET STREQUAL "esp32" OR IDF_TARGET STREQUAL "esp32s2" OR IDF_TARGET STREQUAL "esp32s3")
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,-T,${CMAKE_CURRENT_LIST_DIR}/pyramidic_cold.ld")
endif()

# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
# Rationale: the hot Opus codec objects live in IRAM by default (the measured
# shipped placement): one switch MICROAPP_OPUS_HOT_IRAM controls the whole set
# (entdec, mathops, kiss_fft, and the Xtensa dsps_dotprod_s16_ae32 leaf where
# the target archive provides it). On = the opus_hot_leaves_plus_fft.lf
# fragment; off = empty fragment list so the objects stay in flash. The exact
# target object set stays internal; the .lf changes placement only, never
# output.
if(CONFIG_MICROAPP_OPUS_HOT_IRAM)
    set(microapp_ldfragments "opus_hot_leaves_plus_fft.lf")
else()
    set(microapp_ldfragments)
endif()

idf_component_register(
    SRCS "microapp.c" "pipeline.c" "measure.c" "media.c"
    INCLUDE_DIRS "." "media"
    LDFRAGMENTS ${microapp_ldfragments}
    REQUIRES
        audio_pipeline
        audio_stream
        esp-adf-libs
        pyramidic
        pyramidic_bench
        esp_timer
        audio_board
        pcm5102_i2s_stream
)

target_compile_options(${COMPONENT_LIB} PRIVATE "-O3" "-fstrict-aliasing")

# Rationale: the shipped product keeps the DSP configuration fixed in this
# build recipe: the unified PYRAMID search (>=22.05 kHz, C = 3*floor(F/11025))
# and the search/fine kernel are unconditional in the core. The input page
# size (2,048 B) is also fixed here; only the input reserve count is a
# menuconfig option (MICROAPP_INPUT_RESERVE_PAGES, 0-8; defaults preserve the
# measured shape: 3 everywhere, ESP32-S2 1 via sdkconfig.defaults.esp32s2).
# These geometry defines are forwarded to both the app (which prints the
# effective geometry) and the pyramidic component (which behaves by it), so
# the log cannot disagree with the build.
if("${CONFIG_MICROAPP_INPUT_RESERVE_PAGES}" STREQUAL "")
    # Rationale: fail at configure time rather than compiling a missing
    # reserve count; the empty-string test keeps 0 a legal value.
    message(FATAL_ERROR "CONFIG_MICROAPP_INPUT_RESERVE_PAGES is not set; configure via menuconfig or sdkconfig.defaults")
endif()
set(pyramidic_product_defines
    PYRAMIDIC_INPUT_PAGE_BYTES=2048
    PYRAMIDIC_INPUT_RESERVE_PAGES=${CONFIG_MICROAPP_INPUT_RESERVE_PAGES}
    PYRAMIDIC_OUT_PAGE_SIZE_IN_HALF_WINDOWS=0
    PYRAMIDIC_OUT_START_PAGES=1
    PYRAMIDIC_ELEMENT_FEED_MODE=1
    PYRAMIDIC_ELEMENT_FEED_WAIT_MS=10
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${pyramidic_product_defines})

idf_component_get_property(pyramidic_lib pyramidic COMPONENT_LIB)
if(pyramidic_lib AND TARGET ${pyramidic_lib})
    target_compile_definitions(${pyramidic_lib} PRIVATE ${pyramidic_product_defines})
endif()

# Rationale: these --undefined entries pull the element and the flat core
# into the link at the first libpyramidic.a scan (the archive is scanned once;
# unreferenced objects would otherwise stay unextracted). They are link-order
# controls, not DSP changes; rename an entry if its source symbol changes.
target_link_options(${COMPONENT_LIB} INTERFACE
    "-Wl,--undefined=pyramidic_element_init"
    "-Wl,--undefined=pyramidicCreateStream"
    "-Wl,--undefined=hanning_lut_256")

# Rationale: RISC-V uses default flash text, no custom section; the
# .flash.text.cold alignment inside pyramidic_internal.h is fixed for it, so the
# unified pyramid path builds on C3/C6 without any fallback.

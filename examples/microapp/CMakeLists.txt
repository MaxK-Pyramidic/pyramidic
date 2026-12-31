# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 MaxK
cmake_minimum_required(VERSION 3.16)

# Pyramidic public micro-app.
# Rationale: the app is a consumer of the published component + bench and the
# public ADF only. It is not part of the DSP build and links only published
# components.
set(ADF_PATH $ENV{ADF_PATH})
if(NOT ADF_PATH)
    message(FATAL_ERROR "Please set ADF_PATH to the pinned ADF checkout")
endif()

# Rationale: the app-local audio_board shim must resolve before ADF's empty
# CONFIG_AUDIO_BOARD_CUSTOM board, so it is placed first. ADF's CMakeLists
# appends its own component dirs after this.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components")
include($ENV{ADF_PATH}/CMakeLists.txt)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Rationale: the published tree keeps shared components one level up; a
# self-contained copy does not. Add the directory only when it exists so both
# layouts configure (IDF aborts on a missing entry).
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../../components")
    list(APPEND EXTRA_COMPONENT_DIRS
        "${CMAKE_CURRENT_LIST_DIR}/../../components"
    )
endif()

set(PROJECT_VER "1.0.0")

project(pyramidic_microapp)

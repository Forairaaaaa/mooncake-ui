cmake_minimum_required(VERSION 3.16)

set(MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS
  l1_confetti l1_benchmark l1_thinking_orb l1_cover_flow l1_m3_chat l1_dynamic_island l3_settings l3_meters)
set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "App to build for M5Stack Tab5")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS})
if(NOT MCUI_EXAMPLE_APP IN_LIST MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS)
  message(FATAL_ERROR
    "Unsupported MCUI_EXAMPLE_APP '${MCUI_EXAMPLE_APP}'. "
    "Supported apps: ${MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS}")
endif()

set(MCUI_COVER_FLOW_SHELL_CHROME OFF)

get_filename_component(MOONCAKE_UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
get_filename_component(MCUI_COMPONENT_NAME "${MOONCAKE_UI_DIR}" NAME)
list(APPEND EXTRA_COMPONENT_DIRS "${MOONCAKE_UI_DIR}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_BINARY_DIR}/dependencies.lock")
project(m5stack_tab5_esp32p4)

idf_component_get_property(mcui_component "${MCUI_COMPONENT_NAME}" COMPONENT_LIB)
target_compile_options(${mcui_component} PRIVATE -std=gnu++20 -O2)

cmake_minimum_required(VERSION 3.21)
project(mcui_example_headless LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(MCUI_HEADLESS_SUPPORTED_APPS
    l1_confetti l1_benchmark l1_thinking_orb l1_cover_flow l1_m3_chat l1_dynamic_island l3_settings l3_meters)
set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "Example app to build")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${MCUI_HEADLESS_SUPPORTED_APPS})
if(NOT MCUI_EXAMPLE_APP IN_LIST MCUI_HEADLESS_SUPPORTED_APPS)
  message(FATAL_ERROR
    "Unsupported headless example app '${MCUI_EXAMPLE_APP}'. "
    "Supported apps: ${MCUI_HEADLESS_SUPPORTED_APPS}")
endif()

set(MCUI_BUILD_HEADLESS ON CACHE BOOL "Build the headless backend" FORCE)
set(MCUI_BUILD_WASM OFF CACHE BOOL "Build the WebAssembly backend" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)
if(MCUI_EXAMPLE_APP STREQUAL "l1_cover_flow")
  set(MCUI_RENDER_EFFECTS ON)
  set(MCUI_RENDER_VECTOR ON)
elseif(MCUI_EXAMPLE_APP STREQUAL "l1_dynamic_island")
  set(MCUI_RENDER_EFFECTS OFF)
  set(MCUI_RENDER_VECTOR OFF)
endif()

add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)
add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)

add_executable(mcui_example_headless main.cc)
target_link_libraries(mcui_example_headless PRIVATE mcui_headless mcui_example_${MCUI_EXAMPLE_APP})

add_executable(mcui_l1_microbench microbench.cc)
target_link_libraries(mcui_l1_microbench PRIVATE mcui::render)

foreach(target IN ITEMS mcui_example_headless mcui_l1_microbench)
  target_compile_features(${target} PRIVATE cxx_std_20)
  target_compile_options(${target} PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
endforeach()

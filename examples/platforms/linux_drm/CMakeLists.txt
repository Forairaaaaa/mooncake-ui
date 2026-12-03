cmake_minimum_required(VERSION 3.21)
project(mcui_example_linux_drm LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR
    "The DRM example requires a Linux target. Use a Linux toolchain to cross-compile.")
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
set(MCUI_LINUX_DRM_SUPPORTED_APPS l1_confetti l1_benchmark l1_thinking_orb l3_settings l3_meters)
set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "Example app to build")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${MCUI_LINUX_DRM_SUPPORTED_APPS})
if(NOT MCUI_EXAMPLE_APP IN_LIST MCUI_LINUX_DRM_SUPPORTED_APPS)
  message(FATAL_ERROR
    "Unsupported Linux DRM example app '${MCUI_EXAMPLE_APP}'. "
    "Supported apps: ${MCUI_LINUX_DRM_SUPPORTED_APPS}")
endif()

find_path(MCUI_DRM_UAPI_INCLUDE_DIR NAMES drm.h PATH_SUFFIXES drm libdrm)
if(NOT MCUI_DRM_UAPI_INCLUDE_DIR OR
   NOT EXISTS "${MCUI_DRM_UAPI_INCLUDE_DIR}/drm_mode.h" OR
   NOT EXISTS "${MCUI_DRM_UAPI_INCLUDE_DIR}/drm_fourcc.h")
  message(FATAL_ERROR
    "Linux DRM UAPI headers are missing. Set MCUI_DRM_UAPI_INCLUDE_DIR to the directory "
    "containing drm.h, drm_mode.h, and drm_fourcc.h.")
endif()

set(MCUI_BUILD_HEADLESS OFF CACHE BOOL "Build the headless backend" FORCE)
set(MCUI_BUILD_WASM OFF CACHE BOOL "Build the WebAssembly backend" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)
add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)
add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)

add_executable(mcui_example_linux_drm main.cc drm_display.cc evdev_input.cc)
target_compile_features(mcui_example_linux_drm PRIVATE cxx_std_20)
target_compile_definitions(mcui_example_linux_drm PRIVATE _FILE_OFFSET_BITS=64)
target_compile_options(mcui_example_linux_drm PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_include_directories(mcui_example_linux_drm SYSTEM PRIVATE ${MCUI_DRM_UAPI_INCLUDE_DIR})
target_link_libraries(mcui_example_linux_drm PRIVATE mcui_example_${MCUI_EXAMPLE_APP})

cmake_minimum_required(VERSION 3.21)
project(mcui_example_linux_drm LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "The DRM example requires a Linux target")
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(MCUI_LINUX_DRM_SUPPORTED_APPS l1_benchmark l3_settings)
set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "Example app to build")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${MCUI_LINUX_DRM_SUPPORTED_APPS})
if(NOT MCUI_EXAMPLE_APP IN_LIST MCUI_LINUX_DRM_SUPPORTED_APPS)
  message(FATAL_ERROR "Unsupported DRM app '${MCUI_EXAMPLE_APP}'. "
    "Supported apps: ${MCUI_LINUX_DRM_SUPPORTED_APPS}")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBDRM REQUIRED IMPORTED_TARGET libdrm)

set(MCUI_BUILD_HEADLESS OFF CACHE BOOL "Build the headless backend" FORCE)
set(MCUI_BUILD_WASM OFF CACHE BOOL "Build the WebAssembly backend" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Build library tests" FORCE)
add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)
add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)

add_executable(mcui_example_linux_drm main.cc drm_backend.cc evdev_input.cc)
target_compile_features(mcui_example_linux_drm PRIVATE cxx_std_20)
target_compile_options(mcui_example_linux_drm PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_link_libraries(mcui_example_linux_drm
  PRIVATE mcui_example_${MCUI_EXAMPLE_APP} PkgConfig::LIBDRM)

enable_testing()
add_executable(test_scanout_damage test_scanout_damage.cc)
target_compile_features(test_scanout_damage PRIVATE cxx_std_20)
target_compile_options(test_scanout_damage PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_link_libraries(test_scanout_damage PRIVATE mcui::render)
add_test(NAME test_scanout_damage COMMAND test_scanout_damage)

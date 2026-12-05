cmake_minimum_required(VERSION 3.21)
project(mcui_example_linux_drm_gles LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "DRM GLES requires a Linux target. Configure with a Linux cross-toolchain.")
endif()

set(CMAKE_CXX_EXTENSIONS OFF)
set(supported_apps l1_cover_flow l1_benchmark l1_confetti l1_thinking_orb l3_settings l3_meters)
set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "Example app to build")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${supported_apps})
if(NOT MCUI_EXAMPLE_APP IN_LIST supported_apps)
  message(FATAL_ERROR "Unsupported DRM GLES app '${MCUI_EXAMPLE_APP}'. Choose from ${supported_apps}.")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(DRM_GLES REQUIRED IMPORTED_TARGET libdrm gbm egl glesv2)

set(MCUI_BUILD_GLES ON)
set(MCUI_BUILD_HEADLESS OFF)
if(MCUI_EXAMPLE_APP STREQUAL "l1_cover_flow")
  set(MCUI_RENDER_EFFECTS ON)
  set(MCUI_RENDER_VECTOR ON)
endif()
add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)
add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)

add_executable(mcui_example_linux_drm_gles main.cc drm_egl_display.cc ../linux_drm/evdev_input.cc)
target_compile_features(mcui_example_linux_drm_gles PRIVATE cxx_std_20)
target_compile_definitions(mcui_example_linux_drm_gles PRIVATE _FILE_OFFSET_BITS=64 EGL_NO_X11)
target_compile_options(mcui_example_linux_drm_gles PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_link_options(mcui_example_linux_drm_gles PRIVATE "LINKER:--no-as-needed")
target_link_libraries(mcui_example_linux_drm_gles PRIVATE
  mcui_gles mcui_example_${MCUI_EXAMPLE_APP} PkgConfig::DRM_GLES ${CMAKE_DL_LIBS})

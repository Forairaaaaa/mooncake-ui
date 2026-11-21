cmake_minimum_required(VERSION 3.21)
project(mooncake_ui LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)

function(mcui_compile_settings target)
  target_compile_features(${target} PUBLIC cxx_std_20)
  target_compile_options(${target} PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
endfunction()

add_library(mcui_render
  src/render/types.cc
  src/render/display_list.cc
  src/render/dirty_tracker.cc
  src/render/software_rasterizer.cc
  src/render/canvas.cc
  src/render/compositor.cc
)
add_library(mcui::render ALIAS mcui_render)
target_include_directories(mcui_render PUBLIC include)
mcui_compile_settings(mcui_render)

option(MCUI_BUILD_HEADLESS "Build the headless backend and dial example" ${PROJECT_IS_TOP_LEVEL})
if(MCUI_BUILD_HEADLESS)
  add_library(mcui_headless backends/headless/headless_backend.cc)
  target_include_directories(mcui_headless PUBLIC backends/headless)
  target_link_libraries(mcui_headless PUBLIC mcui::render)
  mcui_compile_settings(mcui_headless)

  add_executable(l1_basic_dial examples/l1_basic_dial/main.cc)
  target_link_libraries(l1_basic_dial PRIVATE mcui_headless)
  mcui_compile_settings(l1_basic_dial)
endif()

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING AND MCUI_BUILD_HEADLESS)
    foreach(test IN ITEMS dirty_tracker compositor)
      add_executable(test_${test} tests/unit/test_main.cc tests/unit/test_${test}.cc)
      mcui_compile_settings(test_${test})
      add_test(NAME test_${test} COMMAND test_${test})
    endforeach()
    target_link_libraries(test_dirty_tracker PRIVATE mcui::render)
    target_link_libraries(test_compositor PRIVATE mcui_headless)
  endif()
endif()

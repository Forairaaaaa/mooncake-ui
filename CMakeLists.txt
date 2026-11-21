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
  src/render/font.cc
  src/render/software_rasterizer.cc
  src/render/canvas.cc
  src/render/compositor.cc
)
add_library(mcui::render ALIAS mcui_render)
target_include_directories(mcui_render PUBLIC include)
mcui_compile_settings(mcui_render)

add_library(mcui_core STATIC
  src/core/id.cc
  src/core/observable.cc
  src/core/gesture.cc
  src/core/hit_test.cc
  src/core/focus.cc
  src/core/animator.cc
  src/core/state_store.cc
  src/core/behaviors.cc
)
add_library(mcui::core ALIAS mcui_core)
target_include_directories(mcui_core PUBLIC include)
target_link_libraries(mcui_core PUBLIC mcui::render)
mcui_compile_settings(mcui_core)

option(MCUI_BUILD_HEADLESS "Build the headless backend and dial example" ${PROJECT_IS_TOP_LEVEL})
if(MCUI_BUILD_HEADLESS)
  add_library(mcui_headless backends/headless/headless_backend.cc)
  target_include_directories(mcui_headless PUBLIC backends/headless)
  target_link_libraries(mcui_headless PUBLIC mcui::render)
  mcui_compile_settings(mcui_headless)

  add_executable(l1_basic_dial examples/l1_basic_dial/main.cc)
  target_link_libraries(l1_basic_dial PRIVATE mcui_headless)
  mcui_compile_settings(l1_basic_dial)

  add_executable(l2_headless_panel examples/l2_headless_panel/main.cc)
  target_link_libraries(l2_headless_panel PRIVATE mcui::core mcui_headless)
  mcui_compile_settings(l2_headless_panel)
endif()

option(MCUI_BUILD_WASM "Build the WebAssembly dial example" OFF)
if(MCUI_BUILD_WASM OR (PROJECT_IS_TOP_LEVEL AND MCUI_BUILD_HEADLESS))
  add_library(mcui_wasm backends/wasm/wasm_backend.cc)
  target_include_directories(mcui_wasm PUBLIC backends/wasm)
  target_link_libraries(mcui_wasm PUBLIC mcui::render)
  mcui_compile_settings(mcui_wasm)
endif()

if(MCUI_BUILD_WASM)
  add_executable(l1_wasm_dial examples/l1_wasm_dial/main.cc)
  target_link_libraries(l1_wasm_dial PRIVATE mcui_wasm)
  mcui_compile_settings(l1_wasm_dial)
  target_link_options(l1_wasm_dial PRIVATE
    --no-entry
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sALLOW_MEMORY_GROWTH=1
    -sEXPORTED_FUNCTIONS=_malloc
    -sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString,HEAPU8
  )
  set_target_properties(l1_wasm_dial PROPERTIES SUFFIX ".js")
  configure_file(examples/l1_wasm_dial/index.html index.html COPYONLY)
  foreach(component IN ITEMS mcui-screen mcui-devtools)
    configure_file(backends/wasm/web/${component}.js web/${component}.js COPYONLY)
  endforeach()
endif()

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING AND MCUI_BUILD_HEADLESS)
    foreach(test IN ITEMS dirty_tracker compositor font m5gfx_backend wasm_backend)
      add_executable(test_${test} tests/unit/test_main.cc tests/unit/test_${test}.cc)
      mcui_compile_settings(test_${test})
      add_test(NAME test_${test} COMMAND test_${test})
    endforeach()
    target_link_libraries(test_dirty_tracker PRIVATE mcui::render)
    target_link_libraries(test_compositor PRIVATE mcui_headless)
    target_link_libraries(test_font PRIVATE mcui::render)
    target_include_directories(test_m5gfx_backend PRIVATE backends/m5gfx)
    target_link_libraries(test_m5gfx_backend PRIVATE mcui::render)
    target_link_libraries(test_wasm_backend PRIVATE mcui_wasm)

    foreach(test IN ITEMS observable input_gesture focus_hit animator_behaviors)
      add_executable(test_${test} tests/unit/test_main.cc tests/unit/test_${test}.cc)
      target_link_libraries(test_${test} PRIVATE mcui::core)
      mcui_compile_settings(test_${test})
      add_test(NAME test_${test} COMMAND test_${test})
    endforeach()
  endif()
endif()

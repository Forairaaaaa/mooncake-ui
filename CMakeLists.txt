cmake_minimum_required(VERSION 3.21)

set(mcui_render_modules
  MCUI_RENDER_VECTOR
  MCUI_RENDER_EFFECTS
  MCUI_RENDER_TTF
  MCUI_RENDER_CODEC_QOI
  MCUI_RENDER_CODEC_PNG
  MCUI_RENDER_CODEC_JPEG
  MCUI_RENDER_CODEC_GIF
)

set(mcui_vector_srcs
  src/render/vector_path.cc
  src/render/vector_rasterizer.cc
)

set(mcui_png_inflate_srcs
  third_party/pngdec/adler32.c
  third_party/pngdec/crc32.c
  third_party/pngdec/inffast.c
  third_party/pngdec/inflate.c
  third_party/pngdec/inftrees.c
  third_party/pngdec/zutil.c
)

function(mcui_media_sources prefix out_sources)
  set(sources)
  if(${prefix}MCUI_RENDER_TTF)
    list(APPEND sources src/render/ttf_font.cc)
  endif()
  if(${prefix}MCUI_RENDER_CODEC_QOI)
    list(APPEND sources src/render/codec_qoi.cc)
  endif()
  if(${prefix}MCUI_RENDER_CODEC_PNG)
    list(APPEND sources src/render/codec_png.cc ${mcui_png_inflate_srcs})
  endif()
  if(${prefix}MCUI_RENDER_CODEC_JPEG)
    list(APPEND sources src/render/codec_jpeg.cc)
  endif()
  if(${prefix}MCUI_RENDER_CODEC_GIF)
    list(APPEND sources src/render/codec_gif.cc)
  endif()
  set(${out_sources} ${sources} PARENT_SCOPE)
endfunction()

function(mcui_media_settings target prefix)
  if(${prefix}MCUI_RENDER_CODEC_PNG)
    set_source_files_properties(${mcui_png_inflate_srcs} PROPERTIES COMPILE_OPTIONS -w)
    set_source_files_properties(src/render/codec_png.cc ${mcui_png_inflate_srcs}
      PROPERTIES COMPILE_DEFINITIONS "Z_SOLO;Z_PREFIX")
    target_include_directories(${target} SYSTEM PRIVATE third_party/pngdec)
  endif()
  if(${prefix}MCUI_RENDER_CODEC_JPEG)
    target_include_directories(${target} SYSTEM PRIVATE third_party/jpegdec)
  endif()
  if(${prefix}MCUI_RENDER_CODEC_GIF)
    target_include_directories(${target} SYSTEM PRIVATE third_party/animatedgif)
  endif()
  if(${prefix}MCUI_RENDER_TTF)
    target_include_directories(${target} SYSTEM PRIVATE third_party/stb)
  endif()
endfunction()

if(ESP_PLATFORM)
  set(mcui_srcs
    src/render/types.cc
    src/render/display_list.cc
    src/render/dirty_tracker.cc
    src/render/font.cc
    src/render/text_layout.cc
    src/render/frame_arena.cc
    src/render/owned_surface.cc
    src/render/software_rasterizer.cc
    src/render/canvas.cc
    src/render/compositor.cc
  )
  if(CONFIG_MCUI_RENDER_VECTOR)
    list(APPEND mcui_srcs ${mcui_vector_srcs})
  endif()
  if(CONFIG_MCUI_RENDER_EFFECTS)
    list(APPEND mcui_srcs src/render/effects.cc)
  endif()
  if(CONFIG_MCUI_ENABLE_CORE)
    list(APPEND mcui_srcs
      src/core/id.cc
      src/core/observable.cc
      src/core/gesture.cc
      src/core/hit_test.cc
      src/core/focus.cc
      src/core/layer_stack.cc
      src/core/transition.cc
      src/core/animator.cc
      src/core/state_store.cc
      src/core/behaviors.cc
    )
  endif()
  if(CONFIG_MCUI_ENABLE_KIT)
    list(APPEND mcui_srcs
      src/kit/theme.cc
      src/kit/default_styles.cc
      src/kit/builder.cc
      src/kit/state_store.cc
      src/kit/roller.cc
      src/kit/number_flow.cc
    )
  endif()
  mcui_media_sources(CONFIG_ mcui_media_srcs)
  idf_component_register(SRCS ${mcui_srcs} ${mcui_media_srcs} INCLUDE_DIRS "include" "backends/m5gfx")
  target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
  target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti>)
  mcui_media_settings(${COMPONENT_LIB} CONFIG_)
  foreach(module IN LISTS mcui_render_modules)
    if(CONFIG_${module})
      target_compile_definitions(${COMPONENT_LIB} PUBLIC ${module}=1)
    endif()
  endforeach()
  return()
endif()

project(mooncake_ui LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)

function(mcui_compile_settings target)
  target_compile_features(${target} PUBLIC cxx_std_20)
  target_compile_options(${target} PRIVATE -Wall -Wextra
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti>)
endfunction()

add_library(mcui_render
  src/render/types.cc
  src/render/display_list.cc
  src/render/dirty_tracker.cc
  src/render/font.cc
  src/render/text_layout.cc
  src/render/frame_arena.cc
  src/render/owned_surface.cc
  src/render/software_rasterizer.cc
  src/render/canvas.cc
  src/render/compositor.cc
)
add_library(mcui::render ALIAS mcui_render)
target_include_directories(mcui_render PUBLIC include)
mcui_compile_settings(mcui_render)
foreach(module IN LISTS mcui_render_modules)
  option(${module} "Enable ${module}" OFF)
  if(${module})
    target_compile_definitions(mcui_render PUBLIC ${module}=1)
  endif()
endforeach()
set(mcui_showcase_enabled ON)
foreach(module IN LISTS mcui_render_modules)
  if(NOT ${module})
    set(mcui_showcase_enabled OFF)
  endif()
endforeach()
if(MCUI_RENDER_VECTOR)
  target_sources(mcui_render PRIVATE ${mcui_vector_srcs})
endif()
if(MCUI_RENDER_EFFECTS)
  target_sources(mcui_render PRIVATE src/render/effects.cc)
endif()
if(MCUI_RENDER_CODEC_PNG)
  enable_language(C)
endif()
mcui_media_sources("" mcui_media_srcs)
target_sources(mcui_render PRIVATE ${mcui_media_srcs})
mcui_media_settings(mcui_render "")

add_library(mcui_core STATIC
  src/core/id.cc
  src/core/observable.cc
  src/core/gesture.cc
  src/core/hit_test.cc
  src/core/focus.cc
  src/core/layer_stack.cc
  src/core/transition.cc
  src/core/animator.cc
  src/core/state_store.cc
  src/core/behaviors.cc
)
add_library(mcui::core ALIAS mcui_core)
target_include_directories(mcui_core PUBLIC include)
target_link_libraries(mcui_core PUBLIC mcui::render)
mcui_compile_settings(mcui_core)

add_library(mcui_kit STATIC
  src/kit/theme.cc
  src/kit/default_styles.cc
  src/kit/builder.cc
  src/kit/state_store.cc
  src/kit/roller.cc
  src/kit/number_flow.cc
)
add_library(mcui::kit ALIAS mcui_kit)
target_include_directories(mcui_kit PUBLIC include)
target_link_libraries(mcui_kit PUBLIC mcui::core mcui::render)
mcui_compile_settings(mcui_kit)

option(MCUI_BUILD_HEADLESS "Build the headless backend and examples" ${PROJECT_IS_TOP_LEVEL})
if(MCUI_BUILD_HEADLESS)
  add_library(mcui_headless backends/headless/headless_backend.cc)
  target_include_directories(mcui_headless PUBLIC backends/headless)
  target_link_libraries(mcui_headless PUBLIC mcui::render)
  mcui_compile_settings(mcui_headless)

  add_executable(l1_basic_dial examples/l1_basic_dial/main.cc)
  target_link_libraries(l1_basic_dial PRIVATE mcui_headless)
  mcui_compile_settings(l1_basic_dial)

  add_executable(l1_nineslice_demo examples/l1_nineslice_demo/main.cc)
  target_link_libraries(l1_nineslice_demo PRIVATE mcui_headless)
  mcui_compile_settings(l1_nineslice_demo)

  add_executable(l2_headless_panel examples/l2_headless_panel/main.cc)
  target_link_libraries(l2_headless_panel PRIVATE mcui::core mcui_headless)
  mcui_compile_settings(l2_headless_panel)

  add_executable(l3_settings_demo examples/l3_settings_demo/main.cc)
  target_link_libraries(l3_settings_demo PRIVATE mcui::kit mcui_headless)
  mcui_compile_settings(l3_settings_demo)
  add_executable(l3_widgets_showcase examples/l3_widgets_showcase/main.cc)
  target_link_libraries(l3_widgets_showcase PRIVATE mcui::kit mcui_headless)
  mcui_compile_settings(l3_widgets_showcase)
  if(MCUI_RENDER_VECTOR)
    add_executable(l1_vector_diagnostics examples/l1_vector_diagnostics/main.cc)
    target_link_libraries(l1_vector_diagnostics PRIVATE mcui_headless)
    mcui_compile_settings(l1_vector_diagnostics)
  endif()
  if(MCUI_RENDER_EFFECTS)
    add_executable(l1_effects_showcase examples/l1_effects_showcase/main.cc)
    target_link_libraries(l1_effects_showcase PRIVATE mcui_headless)
    mcui_compile_settings(l1_effects_showcase)
  endif()
  if(MCUI_RENDER_TTF AND MCUI_RENDER_CODEC_QOI AND MCUI_RENDER_CODEC_PNG AND MCUI_RENDER_CODEC_JPEG)
    add_executable(l1_media_showcase examples/l1_media_showcase/main.cc)
    target_link_libraries(l1_media_showcase PRIVATE mcui_headless)
    mcui_compile_settings(l1_media_showcase)
  endif()
  if(mcui_showcase_enabled)
    add_executable(l1_showcase examples/l1_showcase/main_headless.cc)
    target_link_libraries(l1_showcase PRIVATE mcui_headless)
    target_compile_definitions(l1_showcase PRIVATE MCUI_SHOWCASE_BUILD_TYPE="$<CONFIG>")
    mcui_compile_settings(l1_showcase)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      target_link_options(l1_showcase PRIVATE
        -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc)
    endif()
  endif()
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
  add_executable(l3_widgets_showcase_wasm examples/l3_widgets_showcase/main_wasm.cc)
  target_link_libraries(l3_widgets_showcase_wasm PRIVATE mcui::kit mcui_wasm)
  mcui_compile_settings(l3_widgets_showcase_wasm)
  target_link_options(l3_widgets_showcase_wasm PRIVATE
    --no-entry -sMODULARIZE=1 -sEXPORT_ES6=1 -sALLOW_MEMORY_GROWTH=1
    -sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8)
  set_target_properties(l3_widgets_showcase_wasm PROPERTIES
    SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/l3_widgets_showcase")
  configure_file(examples/l3_widgets_showcase/index.html l3_widgets_showcase/index.html COPYONLY)
  if(mcui_showcase_enabled)
    add_executable(l1_showcase_wasm examples/l1_showcase/main_wasm.cc)
    target_link_libraries(l1_showcase_wasm PRIVATE mcui::render)
    target_compile_definitions(l1_showcase_wasm PRIVATE MCUI_SHOWCASE_BUILD_TYPE="$<CONFIG>")
    mcui_compile_settings(l1_showcase_wasm)
    target_link_options(l1_showcase_wasm PRIVATE
      --no-entry -sMODULARIZE=1 -sEXPORT_ES6=1 -sALLOW_MEMORY_GROWTH=1
      -sABORTING_MALLOC=0 -sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8)
    set_target_properties(l1_showcase_wasm PROPERTIES
      SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/l1_showcase")
    configure_file(examples/l1_showcase/index.html l1_showcase/index.html COPYONLY)
  endif()
endif()

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING AND MCUI_BUILD_HEADLESS)
    foreach(test IN ITEMS dirty_tracker compositor ergonomics font m5gfx_backend wasm_backend
                          raster_quality)
      add_executable(test_${test} tests/unit/test_main.cc tests/unit/test_${test}.cc)
      mcui_compile_settings(test_${test})
      add_test(NAME test_${test} COMMAND test_${test})
    endforeach()
    target_link_libraries(test_dirty_tracker PRIVATE mcui::render)
    target_link_libraries(test_compositor PRIVATE mcui_headless)
    target_link_libraries(test_ergonomics PRIVATE mcui_headless)
    target_link_libraries(test_font PRIVATE mcui::render)
    target_include_directories(test_m5gfx_backend PRIVATE backends/m5gfx)
    target_link_libraries(test_m5gfx_backend PRIVATE mcui::render)
    target_link_libraries(test_wasm_backend PRIVATE mcui_wasm)
    target_link_libraries(test_raster_quality PRIVATE mcui_headless)

    foreach(test IN ITEMS observable input_gesture focus_hit animator_behaviors layer_transition)
      add_executable(test_${test} tests/unit/test_main.cc tests/unit/test_${test}.cc)
      target_link_libraries(test_${test} PRIVATE mcui::core)
      mcui_compile_settings(test_${test})
      add_test(NAME test_${test} COMMAND test_${test})
    endforeach()

    add_executable(test_kit tests/unit/test_main.cc tests/unit/test_kit.cc)
    target_link_libraries(test_kit PRIVATE mcui::kit)
    mcui_compile_settings(test_kit)
    add_test(NAME test_kit COMMAND test_kit)
    if(MCUI_RENDER_VECTOR)
      add_executable(test_vector tests/unit/test_main.cc tests/unit/test_vector.cc)
      target_link_libraries(test_vector PRIVATE mcui_headless)
      mcui_compile_settings(test_vector)
      add_test(NAME test_vector COMMAND test_vector)
    endif()
    if(MCUI_RENDER_EFFECTS)
      add_executable(test_effects tests/unit/test_main.cc tests/unit/test_effects.cc)
      target_link_libraries(test_effects PRIVATE mcui_headless)
      mcui_compile_settings(test_effects)
      add_test(NAME test_effects COMMAND test_effects)
    endif()
    if(MCUI_RENDER_TTF)
      add_executable(test_ttf tests/unit/test_main.cc tests/unit/test_ttf.cc)
      target_link_libraries(test_ttf PRIVATE mcui::render)
      mcui_compile_settings(test_ttf)
      add_test(NAME test_ttf COMMAND test_ttf)
    endif()
    if(MCUI_RENDER_CODEC_QOI OR MCUI_RENDER_CODEC_PNG OR MCUI_RENDER_CODEC_JPEG OR
       MCUI_RENDER_CODEC_GIF)
      add_executable(test_codecs tests/unit/test_main.cc tests/unit/test_codecs.cc)
      target_link_libraries(test_codecs PRIVATE mcui_headless)
      mcui_compile_settings(test_codecs)
      add_test(NAME test_codecs COMMAND test_codecs)
    endif()
  endif()
endif()

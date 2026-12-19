cmake_minimum_required(VERSION 3.21)
project(mcui_example_wasm LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(MCUI_WASM_SINGLE_APPS
  l1_dynamic_island l1_m3_chat l1_cover_flow l3_settings l3_meters
  l1_thinking_orb l1_confetti l1_benchmark l1_app_opening)
set(MCUI_WASM_SUPPORTED_APPS all ${MCUI_WASM_SINGLE_APPS})
set(MCUI_EXAMPLE_APP all CACHE STRING "Example app to build ('all' bundles every example)")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${MCUI_WASM_SUPPORTED_APPS})
if(NOT MCUI_EXAMPLE_APP IN_LIST MCUI_WASM_SUPPORTED_APPS)
  message(FATAL_ERROR "Unsupported WASM example app '${MCUI_EXAMPLE_APP}'. "
                      "Supported apps: ${MCUI_WASM_SUPPORTED_APPS}")
endif()

option(MCUI_WASM_WEBGL "Enable WebGL 2.0 GPU rendering via GlesRenderer" ON)

set(MCUI_BUILD_HEADLESS OFF CACHE BOOL "Build the headless backend" FORCE)
set(MCUI_BUILD_WASM ON CACHE BOOL "Build the WebAssembly backend" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)

if(EMSCRIPTEN AND MCUI_WASM_WEBGL)
  set(MCUI_BUILD_GLES ON CACHE BOOL "Build the OpenGL ES backend" FORCE)
else()
  set(MCUI_BUILD_GLES OFF CACHE BOOL "Build the OpenGL ES backend" FORCE)
endif()

if(MCUI_EXAMPLE_APP STREQUAL "all" OR MCUI_EXAMPLE_APP STREQUAL "l1_cover_flow")
  set(MCUI_RENDER_EFFECTS ON)
  set(MCUI_RENDER_VECTOR ON)
  option(MCUI_COVER_FLOW_SHELL_CHROME "Render rounded metallic iPod shell chrome in portrait mode" OFF)
elseif(MCUI_EXAMPLE_APP STREQUAL "l1_app_opening")
  set(MCUI_RENDER_EFFECTS ON)
elseif(MCUI_EXAMPLE_APP STREQUAL "l1_dynamic_island" OR MCUI_EXAMPLE_APP STREQUAL "l1_m3_chat")
  set(MCUI_RENDER_EFFECTS OFF)
  set(MCUI_RENDER_VECTOR OFF)
endif()

add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)

set(wasm_example_libs)
if(MCUI_EXAMPLE_APP STREQUAL "all")
  foreach(app IN LISTS MCUI_WASM_SINGLE_APPS)
    add_subdirectory(../../apps/${app} example_app_${app})
    target_compile_definitions(mcui_example_${app} PRIVATE MCUI_EXAMPLE_ENTRY_FN=GetExampleApp_${app})
    list(APPEND wasm_example_libs mcui_example_${app})
  endforeach()
else()
  add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)
  list(APPEND wasm_example_libs mcui_example_${MCUI_EXAMPLE_APP})
endif()

if(EMSCRIPTEN)
  set(host_target mcui_example)
  add_executable(${host_target} main.cc)
  set_target_properties(${host_target} PROPERTIES SUFFIX ".js")
  string(JOIN "," exports
    _mcui_init _mcui_resize _mcui_step
    _mcui_app_count _mcui_app_info_json _mcui_select_app
    _mcui_set_renderer _mcui_renderer_mode _mcui_webgl_available
    _mcui_rgba_ptr _mcui_rgba_len _mcui_dirty_count _mcui_dirty_rect
    _mcui_pointer _mcui_key _mcui_wheel _mcui_stats_json)
  target_link_options(${host_target} PRIVATE
    --no-entry
    "-sMODULARIZE=1"
    "-sEXPORT_ES6=1"
    "-sEXPORT_NAME=createMcuiWasm"
    "-sEXPORTED_FUNCTIONS=${exports}"
    "-sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString,stackSave,stackAlloc,stackRestore"
    "-sALLOW_MEMORY_GROWTH=1")
  if(MCUI_WASM_WEBGL)
    target_link_options(${host_target} PRIVATE
      "-sMAX_WEBGL_VERSION=2"
      "-sMIN_WEBGL_VERSION=2")
  endif()

  set(index_html "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html")
  set(workbench_js "${CMAKE_CURRENT_SOURCE_DIR}/web/workbench.js")
  set_property(TARGET ${host_target} APPEND PROPERTY LINK_DEPENDS "${index_html}" "${workbench_js}")
  add_custom_command(TARGET ${host_target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${index_html}" "${workbench_js}"
            "$<TARGET_FILE_DIR:${host_target}>"
    VERBATIM)
else()
  set(host_target mcui_wasm_smoke)
  add_executable(${host_target} main.cc)
endif()

target_compile_features(${host_target} PRIVATE cxx_std_20)
target_compile_options(${host_target} PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_compile_definitions(${host_target} PRIVATE
  MCUI_WASM_ALL_APPS=$<IF:$<STREQUAL:${MCUI_EXAMPLE_APP},all>,1,0>
  MCUI_WASM_SINGLE_APP_ID="${MCUI_EXAMPLE_APP}"
  MCUI_WASM_HAS_GLES=$<IF:$<BOOL:${MCUI_BUILD_GLES}>,1,0>)
target_link_libraries(${host_target} PRIVATE mcui_wasm ${wasm_example_libs})
if(MCUI_BUILD_GLES)
  target_link_libraries(${host_target} PRIVATE mcui_gles)
endif()

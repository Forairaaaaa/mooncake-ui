cmake_minimum_required(VERSION 3.21)
project(mcui_example_wasm LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(MCUI_WASM_SUPPORTED_APPS l1_confetti l1_benchmark l1_thinking_orb l3_settings l3_meters)
set(MCUI_EXAMPLE_APP l1_benchmark CACHE STRING "Example app to build")
set_property(CACHE MCUI_EXAMPLE_APP PROPERTY STRINGS ${MCUI_WASM_SUPPORTED_APPS})
if(NOT MCUI_EXAMPLE_APP IN_LIST MCUI_WASM_SUPPORTED_APPS)
  message(FATAL_ERROR "Unsupported WASM example app '${MCUI_EXAMPLE_APP}'. "
                      "Supported apps: ${MCUI_WASM_SUPPORTED_APPS}")
endif()

set(MCUI_BUILD_HEADLESS OFF CACHE BOOL "Build the headless backend" FORCE)
set(MCUI_BUILD_WASM ON CACHE BOOL "Build the WebAssembly backend" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Build tests" FORCE)
add_subdirectory(../../.. mooncake-ui EXCLUDE_FROM_ALL)
add_subdirectory(../../apps/${MCUI_EXAMPLE_APP} example_app)

if(EMSCRIPTEN)
  set(host_target mcui_example)
  add_executable(${host_target} main.cc)
  set_target_properties(${host_target} PROPERTIES SUFFIX ".js")
  string(JOIN "," exports
    _mcui_init _mcui_step _mcui_rgba_ptr _mcui_rgba_len
    _mcui_dirty_count _mcui_dirty_rect _mcui_pointer _mcui_key)
  target_link_options(${host_target} PRIVATE
    --no-entry
    "-sEXPORTED_FUNCTIONS=${exports}"
    "-sEXPORTED_RUNTIME_METHODS=HEAPU8,stackSave,stackAlloc,stackRestore"
    "-sALLOW_MEMORY_GROWTH=1")

  set(index_html "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html")
  set(screen_js "${CMAKE_CURRENT_SOURCE_DIR}/../../../backends/wasm/web/mcui-screen.js")
  set_property(TARGET ${host_target} APPEND PROPERTY LINK_DEPENDS "${index_html}" "${screen_js}")
  add_custom_command(TARGET ${host_target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${index_html}" "${screen_js}"
            "$<TARGET_FILE_DIR:${host_target}>"
    VERBATIM)
else()
  set(host_target mcui_wasm_smoke)
  add_executable(${host_target} main.cc)
endif()

target_compile_features(${host_target} PRIVATE cxx_std_20)
target_compile_options(${host_target} PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_link_libraries(${host_target} PRIVATE mcui_wasm mcui_example_${MCUI_EXAMPLE_APP})

get_filename_component(MOONCAKE_UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
get_filename_component(MCUI_COMPONENT_NAME "${MOONCAKE_UI_DIR}" NAME)

set(app_sources main.cc)
set(asset_apps l3_settings l1_thinking_orb l1_cover_flow l1_m3_chat l1_dynamic_island l3_meters)
if(NOT MCUI_EXAMPLE_APP IN_LIST asset_apps)
  list(APPEND app_sources "../../../apps/${MCUI_EXAMPLE_APP}/app.cc")
endif()

idf_component_register(
  SRCS ${app_sources}
  INCLUDE_DIRS "." "../../.."
  REQUIRES ${MCUI_COMPONENT_NAME} M5GFX nvs_flash esp_driver_ppa esp_hw_support esp_timer
)

if(MCUI_EXAMPLE_APP STREQUAL "l1_cover_flow")
  option(MCUI_COVER_FLOW_SHELF_CACHE "Cache Cover Flow shelves, flip wings, and the open card" ON)
  if(NOT CONFIG_MCUI_RENDER_EFFECTS OR NOT CONFIG_MCUI_RENDER_VECTOR)
    message(FATAL_ERROR
      "l1_cover_flow requires CONFIG_MCUI_RENDER_EFFECTS=y and CONFIG_MCUI_RENDER_VECTOR=y. "
      "Use a fresh SDKCONFIG with -DSDKCONFIG_DEFAULTS=\"sdkconfig.defaults;sdkconfig.defaults.cover_flow\".")
  endif()
endif()

if(MCUI_EXAMPLE_APP IN_LIST asset_apps)
  add_subdirectory("../../../apps/${MCUI_EXAMPLE_APP}" "${CMAKE_BINARY_DIR}/example_app")
  target_link_libraries(${COMPONENT_LIB} PRIVATE mcui_example_${MCUI_EXAMPLE_APP})
endif()

if(MCUI_EXAMPLE_APP MATCHES "^(l3_settings|l1_cover_flow|l1_m3_chat|l1_dynamic_island)$")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MCUI_TAB5_TOUCH=1)
endif()

target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20 -Wall -Wextra -fno-exceptions -fno-rtti)
idf_component_get_property(m5gfx_dir M5GFX COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} SYSTEM PRIVATE "${m5gfx_dir}/src")

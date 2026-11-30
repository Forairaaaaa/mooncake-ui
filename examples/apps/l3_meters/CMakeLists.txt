option(MCUI_EXAMPLE_FETCH_ASSETS "Download and bake Inter Tight meter fonts" ON)

find_program(MCUI_METERS_PYTHON python3 REQUIRED NO_CMAKE_FIND_ROOT_PATH)
set(asset_mode --fallback)
if(MCUI_EXAMPLE_FETCH_ASSETS)
  execute_process(COMMAND "${MCUI_METERS_PYTHON}" -c "import PIL"
                  RESULT_VARIABLE pillow_status OUTPUT_QUIET ERROR_QUIET)
  if(pillow_status STREQUAL "0")
    set(asset_mode "")
  else()
    find_program(MCUI_METERS_UV uv HINTS /opt/homebrew/bin NO_CMAKE_FIND_ROOT_PATH)
    if(MCUI_METERS_UV)
      set(asset_mode --uv "${MCUI_METERS_UV}")
    else()
      set(asset_mode --fallback --warn-missing-pillow)
    endif()
  endif()
endif()

set(asset_script "${CMAKE_CURRENT_SOURCE_DIR}/prepare_assets.py")
set(font_baker "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/asset_baker/bake_font.py")
set(asset_downloads "${CMAKE_CURRENT_BINARY_DIR}/downloads")
set(asset_output "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(asset_header "${asset_output}/l3_meters_assets.h")
set(asset_config "${CMAKE_CURRENT_BINARY_DIR}/asset_config.txt")
file(GENERATE OUTPUT "${asset_config}" CONTENT "${MCUI_METERS_PYTHON};${asset_mode}\n")

add_custom_command(
  OUTPUT "${asset_header}"
  COMMAND "${MCUI_METERS_PYTHON}" "${asset_script}"
          --downloads "${asset_downloads}" --output "${asset_output}"
          --baker "${font_baker}" ${asset_mode}
  DEPENDS "${asset_script}" "${asset_config}" "${font_baker}"
  VERBATIM)

add_library(mcui_example_l3_meters STATIC app.cc meters.cc "${asset_header}")
target_include_directories(mcui_example_l3_meters
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../.."
  PRIVATE "${asset_output}")
if(ESP_PLATFORM)
  idf_component_get_property(mcui_component "${MCUI_COMPONENT_NAME}" COMPONENT_LIB)
  target_link_libraries(mcui_example_l3_meters PUBLIC "${mcui_component}")
else()
  target_link_libraries(mcui_example_l3_meters PUBLIC mcui::kit)
endif()
target_compile_features(mcui_example_l3_meters PUBLIC cxx_std_20)
target_compile_options(mcui_example_l3_meters PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)

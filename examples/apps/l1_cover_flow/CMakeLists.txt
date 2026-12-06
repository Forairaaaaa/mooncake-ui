option(MCUI_EXAMPLE_FETCH_ASSETS "Download example assets at build time" ON)
option(MCUI_COVER_FLOW_SHELL_CHROME "Render rounded metallic iPod shell chrome in portrait mode" OFF)
option(MCUI_COVER_FLOW_SHELF_CACHE "Cache Cover Flow shelves, flip wings, and the open card" OFF)
find_program(MCUI_COVER_FLOW_PYTHON NAMES python3 REQUIRED NO_CMAKE_FIND_ROOT_PATH)
find_program(MCUI_COVER_FLOW_UV NAMES uv HINTS /opt/homebrew/bin NO_CMAKE_FIND_ROOT_PATH)

set(asset_mode)
if(NOT MCUI_EXAMPLE_FETCH_ASSETS)
  list(APPEND asset_mode --offline)
endif()
if(MCUI_COVER_FLOW_UV)
  list(APPEND asset_mode --uv "${MCUI_COVER_FLOW_UV}")
endif()
set(asset_script "${CMAKE_CURRENT_SOURCE_DIR}/prepare_assets.py")
set(asset_bakers "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/asset_baker")
set(asset_output "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(asset_header "${asset_output}/l1_cover_flow_assets.h")
set(asset_config "${CMAKE_CURRENT_BINARY_DIR}/asset_config.txt")
file(GENERATE OUTPUT "${asset_config}" CONTENT "${MCUI_COVER_FLOW_PYTHON};${asset_mode}\n")

add_custom_command(
  OUTPUT "${asset_header}"
  COMMAND "${MCUI_COVER_FLOW_PYTHON}" "${asset_script}"
          --downloads "${CMAKE_CURRENT_BINARY_DIR}/downloads" --output "${asset_output}"
          --bakers "${asset_bakers}" ${asset_mode}
  DEPENDS "${asset_script}" "${asset_config}" "${asset_bakers}/bake_font.py"
          "${asset_bakers}/bake_image.py"
  VERBATIM)

add_library(mcui_example_l1_cover_flow STATIC app.cc click_wheel.cc "${asset_header}")
target_include_directories(mcui_example_l1_cover_flow
  PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../.."
  PRIVATE "${asset_output}")
if(ESP_PLATFORM)
  idf_component_get_property(mcui_component "${MCUI_COMPONENT_NAME}" COMPONENT_LIB)
  target_link_libraries(mcui_example_l1_cover_flow PUBLIC "${mcui_component}")
else()
  target_link_libraries(mcui_example_l1_cover_flow PUBLIC mcui::core mcui::render)
endif()
target_compile_features(mcui_example_l1_cover_flow PUBLIC cxx_std_20)
target_compile_options(mcui_example_l1_cover_flow PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
target_compile_definitions(mcui_example_l1_cover_flow PRIVATE
  MCUI_COVER_FLOW_SHELL_CHROME=$<BOOL:${MCUI_COVER_FLOW_SHELL_CHROME}>
  MCUI_COVER_FLOW_SHELF_CACHE=$<BOOL:${MCUI_COVER_FLOW_SHELF_CACHE}>)

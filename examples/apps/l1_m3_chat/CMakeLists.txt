option(MCUI_EXAMPLE_FETCH_ASSETS "Download example assets at build time" ON)
find_program(MCUI_M3_CHAT_PYTHON NAMES python3 REQUIRED NO_CMAKE_FIND_ROOT_PATH)
find_program(MCUI_M3_CHAT_UV NAMES uv HINTS /opt/homebrew/bin NO_CMAKE_FIND_ROOT_PATH)

set(asset_mode)
if(NOT MCUI_EXAMPLE_FETCH_ASSETS)
  list(APPEND asset_mode --offline)
endif()
if(MCUI_M3_CHAT_UV)
  list(APPEND asset_mode --uv "${MCUI_M3_CHAT_UV}")
endif()
set(asset_script "${CMAKE_CURRENT_SOURCE_DIR}/prepare_assets.py")
set(asset_bakers "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/asset_baker")
set(asset_output "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(asset_header "${asset_output}/l1_m3_chat_assets.h")
set(asset_config "${CMAKE_CURRENT_BINARY_DIR}/asset_config.txt")
file(GENERATE OUTPUT "${asset_config}" CONTENT "${MCUI_M3_CHAT_PYTHON};${asset_mode}\n")

add_custom_command(
  OUTPUT "${asset_header}"
  COMMAND "${MCUI_M3_CHAT_PYTHON}" "${asset_script}"
          --downloads "${CMAKE_CURRENT_BINARY_DIR}/downloads" --output "${asset_output}"
          --bakers "${asset_bakers}" ${asset_mode}
  DEPENDS "${asset_script}" "${asset_config}" "${asset_bakers}/bake_font.py"
  VERBATIM)

add_library(mcui_example_l1_m3_chat STATIC app.cc "${asset_header}")
target_include_directories(mcui_example_l1_m3_chat
  PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../.."
  PRIVATE "${asset_output}")
if(ESP_PLATFORM)
  idf_component_get_property(mcui_component "${MCUI_COMPONENT_NAME}" COMPONENT_LIB)
  target_link_libraries(mcui_example_l1_m3_chat PUBLIC "${mcui_component}")
else()
  target_link_libraries(mcui_example_l1_m3_chat PUBLIC mcui::core mcui::render)
endif()
target_compile_features(mcui_example_l1_m3_chat PUBLIC cxx_std_20)
target_compile_options(mcui_example_l1_m3_chat PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)

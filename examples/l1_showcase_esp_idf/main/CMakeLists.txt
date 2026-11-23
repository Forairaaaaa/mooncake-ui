get_filename_component(mcui_component_dir "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
get_filename_component(mcui_component_name "${mcui_component_dir}" NAME)
idf_component_register(SRCS "main.cc" PRIV_REQUIRES "${mcui_component_name}" esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)

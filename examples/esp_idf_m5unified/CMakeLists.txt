cmake_minimum_required(VERSION 3.21)

get_filename_component(mcui_component_dir "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
list(APPEND EXTRA_COMPONENT_DIRS "${mcui_component_dir}")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(mcui_m5unified_demo)

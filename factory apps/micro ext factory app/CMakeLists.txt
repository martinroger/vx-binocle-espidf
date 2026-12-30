# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# Board layer shared with the main app, and the web part shared by the factory apps
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../common/board_io ${CMAKE_CURRENT_LIST_DIR}/../../common/micro_ext
                         ${CMAKE_CURRENT_LIST_DIR}/../../common/factory_core)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(micro_ext_factory)

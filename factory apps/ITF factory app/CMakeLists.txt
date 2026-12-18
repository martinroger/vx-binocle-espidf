# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.5)

# Hardware revision choice (pre-v0.3 / v0.3 / v0.4) and the v0.4 FRAM driver, shared with the interface board app
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../common/hw_revision ${CMAKE_CURRENT_LIST_DIR}/../../common/fram)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ITF_factory)
add_compile_options("-Wno-missing-field-initializers")
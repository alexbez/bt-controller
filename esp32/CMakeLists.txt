cmake_minimum_required(VERSION 3.16)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# Fetch once per build directory, including the matching BTstack submodule.
include(FetchContent)
FetchContent_Declare(bluepad32
    GIT_REPOSITORY https://github.com/ricardoquesada/bluepad32.git
    GIT_TAG d49ff7afb30ea29317d913b1fdea4434515cfe6e
    GIT_SUBMODULES external/btstack
    GIT_SUBMODULES_RECURSE TRUE)
FetchContent_GetProperties(bluepad32)
if(NOT bluepad32_POPULATED)
    FetchContent_Populate(bluepad32)
endif()
set(BLUEPAD32_ROOT "${bluepad32_SOURCE_DIR}")
set(ENV{BTSTACK_ROOT} "${bluepad32_SOURCE_DIR}/external/btstack")
set(EXTRA_COMPONENT_DIRS "${bluepad32_SOURCE_DIR}/src/components")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include($ENV{BTSTACK_ROOT}/port/esp32/components/btstack/cmake/BTstack_project.cmake)
project(ds4_monitor)
if(NOT IDF_TARGET STREQUAL "esp32")
    message(FATAL_ERROR "DualShock 4 requires Bluetooth Classic: use the original ESP32.")
endif()

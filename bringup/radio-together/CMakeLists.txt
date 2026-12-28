cmake_minimum_required(VERSION 3.22)
# Set here because the Makefile's environment only names the common file, and this wins over it.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../sdkconfig.common;${CMAKE_CURRENT_LIST_DIR}/../wifi/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/../ble-keyboard/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(radio-together)

cmake_minimum_required(VERSION 3.22)
# The C6's program, sent by c6-update: never flash it with the Makefile, whose port is the P4's.
# Only this file: the common one, which the Makefile's environment names, is the P4's.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
if(MODE STREQUAL "trial")
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.trial")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(c6-firmware)

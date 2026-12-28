cmake_minimum_required(VERSION 3.22)
# Set here because the Makefile's environment only names the common file, and this wins over it.
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../sdkconfig.common;${CMAKE_CURRENT_LIST_DIR}/../wifi/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/../ble-keyboard/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
# MODE=alone needs no keyboard and nobody there. More words try settings: MODE=alone-core0-cache takes
# tries/core0.defaults and tries/cache.defaults too.
if(MODE)
    string(REPLACE "-" ";" words "${MODE}")
    foreach(word ${words})
        set(file "${CMAKE_CURRENT_LIST_DIR}/tries/${word}.defaults")
        if(NOT EXISTS "${file}")
            message(FATAL_ERROR "MODE=${MODE}: there is no ${file}")
        endif()
        list(APPEND SDKCONFIG_DEFAULTS "${file}")
    endforeach()
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(radio-together)

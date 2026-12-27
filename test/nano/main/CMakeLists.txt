include(${CMAKE_CURRENT_LIST_DIR}/../../../platform/nano/kernel.cmake)
idf_component_register(SRCS "../runner.c"
                       PRIV_REQUIRES ${NANO_REQUIRES} esp_app_format esp_driver_gptimer)
nano_add_kernel()
# The Makefile makes the files. The header is there because nano.py flashes only when the program
# is another: with it, another image makes another program.
nano_add_rom(${NANO_ROOT}/build/nano/test/rom ${CMAKE_CURRENT_BINARY_DIR}/rom-table.h)
add_dependencies(${COMPONENT_LIB} rom_image)
target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(${COMPONENT_LIB} PRIVATE ${NANO_ROOT}/test ${NANO_ROOT}/test/nano)

# The tests of tests.txt, and the table that gives the runner their names and functions.
# In each file, kernel_main gets the test's name.
set(list ${NANO_ROOT}/test/nano/tests.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${list})
file(STRINGS ${list} lines REGEX "^[^#]")
set(known "")
set(declarations "")
set(rows "")
foreach(line IN LISTS lines)
    string(REGEX MATCH "^([^ ]+) +([^ ]+) *(.*)$" _ "${line}")
    set(name ${CMAKE_MATCH_1})
    set(file ${NANO_ROOT}/${CMAKE_MATCH_2})
    set(mark "${CMAKE_MATCH_3}")
    string(REGEX REPLACE ":.*" "" name ${name}) # the rest is an argument
    if(file IN_LIST known OR mark STREQUAL "skip")
        list(APPEND known ${file})
        continue()
    endif()
    list(APPEND known ${file})
    string(REPLACE "-" "_" function test_${name})
    target_sources(${COMPONENT_LIB} PRIVATE ${file})
    set_source_files_properties(${file} PROPERTIES COMPILE_DEFINITIONS kernel_main=${function})
    string(APPEND declarations "void ${function}(void);\n")
    string(APPEND rows "    { \"${name}\", ${function} },\n")
endforeach()

file(GLOB common CONFIGURE_DEPENDS ${NANO_ROOT}/test/platform/*.c ${NANO_ROOT}/test/kernel/*.c
     ${NANO_ROOT}/test/kshell/*.c)
foreach(file IN LISTS common)
    if(NOT file IN_LIST known)
        message(FATAL_ERROR "${file} isn't in ${list}")
    endif()
endforeach()

set(table ${CMAKE_CURRENT_BINARY_DIR}/tests.c)
file(CONFIGURE OUTPUT ${table} @ONLY CONTENT
     "#include \"runner.h\"\n\n@declarations@\nconst Test tests[] = {\n@rows@    { 0, 0 },\n};\n")
target_sources(${COMPONENT_LIB} PRIVATE ${table})

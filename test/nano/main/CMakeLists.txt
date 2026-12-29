include(${CMAKE_CURRENT_LIST_DIR}/../../../platform/nano/kernel.cmake)
idf_component_register(SRCS "${NANO_ROOT}/platform/nano/main.c" "${NANO_ROOT}/test/build/main.c"
                            "${NANO_ROOT}/test/check.c" "${NANO_ROOT}/test/resource-files.c"
                       PRIV_REQUIRES ${NANO_REQUIRES} esp_driver_gptimer
                       LDFRAGMENTS "${NANO_ROOT}/platform/nano/linker.lf" WHOLE_ARCHIVE)
nano_add_kernel()
# The Makefile makes the files. The header is there because the PC tool flashes only when the
# program is another: with it, another image makes another program.
nano_add_rom(${NANO_ROOT}/build/nano/test/rom ${CMAKE_CURRENT_BINARY_DIR}/rom-table.h)
add_dependencies(${COMPONENT_LIB} rom_image)
target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${NANO_ROOT}/test)

# Runs make-table.py for the board, and stops if the list is wrong.
function(make_table argument result)
    execute_process(COMMAND ${NANO_ROOT}/test/make-table.py --nano ${argument}
                    OUTPUT_VARIABLE output OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    string(REPLACE "\n" ";" output "${output}")
    set(${result} ${output} PARENT_SCOPE)
endfunction()

# The script sees all the files of these folders, so a new one makes CMake run again.
file(GLOB all CONFIGURE_DEPENDS ${NANO_ROOT}/test/platform/*.c ${NANO_ROOT}/test/kernel/*.c
     ${NANO_ROOT}/test/kshell/*.c)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             ${NANO_ROOT}/test/tests.txt ${NANO_ROOT}/test/make-table.py)

# In each file kernel_main gets a name after its path, as in make-table.py.
make_table(--files files)
foreach(file IN LISTS files ITEMS test/build/fails.c test/nano/program-file.c)
    string(REGEX REPLACE "[/-]" "_" function ${file})
    string(REGEX REPLACE "\\.c$" "" function ${function})
    target_sources(${COMPONENT_LIB} PRIVATE ${NANO_ROOT}/${file})
    set_source_files_properties(${NANO_ROOT}/${file} PROPERTIES
                                COMPILE_DEFINITIONS kernel_main=${function})
endforeach()

set(table ${CMAKE_CURRENT_BINARY_DIR}/tests.c)
make_table(${table} nothing)
target_sources(${COMPONENT_LIB} PRIVATE ${table})

include(${CMAKE_CURRENT_LIST_DIR}/../kernel.cmake)
idf_component_register(SRCS "../main.c" PRIV_REQUIRES ${NANO_REQUIRES} LDFRAGMENTS ../linker.lf
                       WHOLE_ARCHIVE)
nano_add_kernel()
nano_add_rom(${NANO_ROOT}/rom)
target_sources(${COMPONENT_LIB} PRIVATE ${NANO_ROOT}/kernel/main.c)

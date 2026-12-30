include(${CMAKE_CURRENT_LIST_DIR}/../kernel.cmake)
idf_component_register(SRCS "../main.c" PRIV_REQUIRES ${NANO_REQUIRES} esp_driver_gptimer LDFRAGMENTS ../linker.lf ../keep.lf
                       WHOLE_ARCHIVE)
nano_add_kernel()
# Only for the tests, which are not in the kernel: this C library function, and above esp_driver_gptimer.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,-u,__getreent")
nano_add_rom(${NANO_ROOT}/rom)
target_sources(${COMPONENT_LIB} PRIVATE ${NANO_ROOT}/kernel/main.c)

include(${CMAKE_CURRENT_LIST_DIR}/../kernel.cmake)
idf_component_register(SRCS "../main.c" PRIV_REQUIRES ${NANO_REQUIRES})
nano_add_kernel()
target_sources(${COMPONENT_LIB} PRIVATE ${NANO_ROOT}/kernel/main.c)

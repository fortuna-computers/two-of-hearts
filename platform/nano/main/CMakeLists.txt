include(${CMAKE_CURRENT_LIST_DIR}/../kernel.cmake)
idf_component_register(SRCS "../main.c" PRIV_REQUIRES ${NANO_REQUIRES} esp_driver_gptimer LDFRAGMENTS ../linker.lf ../keep.lf
                       WHOLE_ARCHIVE)
nano_add_kernel()
# Only for the tests, which are not in the kernel: this C library function, and above esp_driver_gptimer.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,-u,__getreent")
# And what test/nano/interfaces.c makes interfaces with. The test can't have its own: they share variables
# with the functions that the kernel uses.
foreach(name esp_netif_new esp_netif_destroy esp_netif_action_start esp_netif_action_connected
             esp_netif_action_disconnected esp_netif_action_stop _g_esp_netif_netstack_default_eth)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,-u,${name}")
endforeach()
nano_add_rom(${NANO_ROOT}/rom)
target_sources(${COMPONENT_LIB} PRIVATE ${NANO_ROOT}/kernel/main.c)

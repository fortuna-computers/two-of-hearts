idf_component_register(SRCS "main.c" "areas.c" "traps.c" "traps.S" "program.S"
                       PRIV_INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_hw_support esp_mm esp_psram esp_system esp_timer freertos hal heap riscv soc)
# areas.c and traps.c have the functions that take their place.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=esp_cpu_configure_region_protection" "-Wl,--wrap=vTaskSwitchContext"
    "-Wl,--wrap=xt_unhandled_exception" "-Wl,--wrap=panicHandler")

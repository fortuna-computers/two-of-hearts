idf_component_register(SRCS "main.c" "block.c"
                       PRIV_REQUIRES esp_driver_uart esp_rom esp_timer vfs)

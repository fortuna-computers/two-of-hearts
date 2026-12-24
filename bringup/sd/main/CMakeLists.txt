idf_component_register(SRCS "main.c" "card.c" "file_test.c"
                       PRIV_REQUIRES fatfs sdmmc esp_driver_sdmmc esp_driver_gpio esp_hw_support
                                     esp_timer)

idf_component_register(SRCS "main.c" "wiring.c" "screens.c"
                       PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer esp_hw_support)

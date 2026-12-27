idf_component_register(SRCS "main.c" "link.c" "hid.c" "keys.c"
                       PRIV_REQUIRES bt esp_event esp_hosted esp_system esp_timer nvs_flash)

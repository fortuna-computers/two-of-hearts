# The speed test is the Wi-Fi's, unchanged.
set(WIFI ../../wifi/main)

idf_component_register(SRCS "main.c" "net.c" "control.c" "${WIFI}/server.c" "${WIFI}/table.c"
                       PRIV_INCLUDE_DIRS "." "${WIFI}"
                       PRIV_REQUIRES esp_driver_gpio esp_eth esp_event esp_netif esp_rom esp_timer lwip)

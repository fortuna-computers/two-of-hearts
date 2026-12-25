set(NETWORK "${CMAKE_CURRENT_LIST_DIR}/../network.txt")
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT EXISTS "${NETWORK}")
    message(FATAL_ERROR "bringup/wifi/network.txt is missing. Write it with two lines: "
                        "the network's name, then its password. Git ignores it.")
endif()

idf_component_register(SRCS "main.c" "net.c" "table.c" "server.c"
                       PRIV_REQUIRES esp_hosted esp_wifi esp_event esp_netif esp_rom esp_timer lwip nvs_flash
                       EMBED_TXTFILES "${NETWORK}")

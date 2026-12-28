# The parts already tested alone are compiled from their own tests, unchanged.
set(WIFI ../../wifi/main)
set(KEYBOARD ../../ble-keyboard/main)
set(CARD_VIDEO ../../sd-video/main)

set(NETWORK "${CMAKE_CURRENT_LIST_DIR}/../../wifi/network.txt")
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT EXISTS "${NETWORK}")
    message(FATAL_ERROR "bringup/wifi/network.txt is missing. Write it with two lines: "
                        "the network's name, then its password. Git ignores it.")
endif()

idf_component_register(SRCS "main.c" "cases.c" "threads.c" "keyboard.c" "net.c" "picture.c" "share.c"
                            "${WIFI}/server.c" "${WIFI}/table.c"
                            "${KEYBOARD}/link.c" "${KEYBOARD}/hid.c" "${KEYBOARD}/keys.c"
                            "${CARD_VIDEO}/card.c" "${CARD_VIDEO}/file_test.c"
                            "${CARD_VIDEO}/screens.c" "${CARD_VIDEO}/video.c"
                            "${CARD_VIDEO}/wiring.c"
                       PRIV_INCLUDE_DIRS "." "${WIFI}" "${KEYBOARD}" "${CARD_VIDEO}"
                       PRIV_REQUIRES bt esp_driver_gpio esp_driver_sdmmc esp_event esp_hosted
                                     esp_hw_support esp_lcd esp_netif esp_rom esp_system esp_timer
                                     esp_wifi fatfs lwip nvs_flash sdmmc
                       EMBED_TXTFILES "${NETWORK}")
if(CONFIG_TRY_THREADS_ON_CORE_0)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=xTaskCreatePinnedToCore"
                                                     "-Wl,--wrap=xTaskCreateStaticPinnedToCore")
endif()
# The palette lookup's cost is part of what this firmware measures: IDF's default, -Og, is for
# debugging.
set_source_files_properties("${CARD_VIDEO}/video.c" PROPERTIES COMPILE_OPTIONS "-O2")

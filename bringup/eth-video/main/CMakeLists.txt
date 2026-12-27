# The parts already tested are compiled from their own tests, unchanged.
set(ETHERNET ../../eth/main)
set(WIFI ../../wifi/main)
set(PICTURE ../../radio-together/main)
set(VIDEO ../../sd-video/main)

idf_component_register(SRCS "main.c" "cases.c" "shapes.c"
                            "${ETHERNET}/net.c" "${WIFI}/server.c" "${WIFI}/table.c"
                            "${PICTURE}/picture.c"
                            "${VIDEO}/screens.c" "${VIDEO}/video.c" "${VIDEO}/wiring.c"
                       # Our own first: some of the other folders have a cases.h too.
                       PRIV_INCLUDE_DIRS "." "${ETHERNET}" "${WIFI}" "${PICTURE}" "${VIDEO}"
                       PRIV_REQUIRES esp_driver_gpio esp_eth esp_event esp_hw_support esp_lcd
                                     esp_netif esp_rom esp_timer lwip)
# The palette lookup's cost is part of what this firmware measures: IDF's default, -Og, is for
# debugging.
set_source_files_properties("${VIDEO}/video.c" PROPERTIES COMPILE_OPTIONS "-O2")

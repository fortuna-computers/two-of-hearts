# The parts already tested are compiled from their own tests, unchanged.
set(PICTURE ../../radio-together/main)
set(VIDEO ../../sd-video/main)

idf_component_register(SRCS "main.c" "slot.c"
                            "${PICTURE}/picture.c"
                            "${VIDEO}/screens.c" "${VIDEO}/video.c" "${VIDEO}/wiring.c"
                       PRIV_INCLUDE_DIRS "." "${PICTURE}" "${VIDEO}"
                       PRIV_REQUIRES esp_driver_gpio esp_driver_sdmmc esp_hw_support esp_lcd
                                     esp_timer log sdmmc)
# The palette lookup's cost is part of what this firmware measures: IDF's default, -Og, is for
# debugging.
set_source_files_properties("${VIDEO}/video.c" PROPERTIES COMPILE_OPTIONS "-O2")

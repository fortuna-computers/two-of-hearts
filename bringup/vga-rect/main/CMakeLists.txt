idf_component_register(SRCS "main.c" "wiring.c" "video.c" "picture.c" "rect.c" "check.c" "load.c"
                            "demo.c"
                       PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer esp_hw_support esp_mm
                                     esp_driver_dma esp_driver_ppa)
# The palette lookup's cost is what this firmware measures: IDF's default, -Og, is for debugging.
set_source_files_properties("video.c" PROPERTIES COMPILE_OPTIONS "-O2")

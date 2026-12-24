idf_component_register(SRCS "main.c" "wiring.c" "video.c" "screens.c" "load.c"
                       PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer esp_hw_support)
# The palette lookup's cost is what this firmware measures: IDF's default, -Og, is for debugging.
set_source_files_properties("video.c" PROPERTIES COMPILE_OPTIONS "-O2")

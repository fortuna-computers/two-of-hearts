# The load and the wiring are compiled from the test before this one, unchanged; the font is the OS's.
set(WIDE ../../vga-wide-palette/main)
set(FONT ../../../kernel/utilities)

idf_component_register(SRCS "main.c" "checks.c" "pages.c" "text.c" "video.c"
                            "${WIDE}/load.c" "${WIDE}/wiring.c" "${FONT}/font.c"
                       # Our own first: the other folder has a video.h too.
                       PRIV_INCLUDE_DIRS "." "${WIDE}" "${FONT}"
                       PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer esp_hw_support)
# The cost of making the lines is what this firmware measures: IDF's default, -Og, is for debugging.
set_source_files_properties("video.c" "text.c" PROPERTIES COMPILE_OPTIONS "-O2")

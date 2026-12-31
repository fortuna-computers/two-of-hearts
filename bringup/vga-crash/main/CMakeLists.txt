# The video before the crash, the text and the wiring are compiled from the tests before this one,
# unchanged; the font is the OS's.
set(TEXT ../../vga-text/main)
set(WIDE ../../vga-wide-palette/main)
set(FONT ../../../kernel/utilities)

idf_component_register(SRCS "main.c" "crash-video.c" "checks.c"
                            "${TEXT}/pages.c" "${TEXT}/text.c" "${TEXT}/video.c"
                            "${WIDE}/wiring.c" "${FONT}/font.c"
                       # In this order: two of the folders have a video.h, and two a checks.h.
                       PRIV_INCLUDE_DIRS "." "${TEXT}" "${WIDE}" "${FONT}"
                       PRIV_REQUIRES esp_lcd esp_driver_gpio esp_timer esp_hw_support esp_system
                                     esp_hal_lcd esp_hal_dma esp_hal_gpio esp_rom)
# As in the test before; and the pins are sampled faster than one pixel only without -Og.
set_source_files_properties("checks.c" "${TEXT}/video.c" "${TEXT}/text.c"
                            PROPERTIES COMPILE_OPTIONS "-O2")

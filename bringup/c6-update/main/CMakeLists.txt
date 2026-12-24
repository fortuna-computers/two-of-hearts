set(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/../../c6-firmware/build/c6-firmware.bin")
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT EXISTS "${FIRMWARE}")
    message(FATAL_ERROR "The C6's firmware is not built. First: make build T=c6-firmware")
endif()

idf_component_register(SRCS "main.c" "image.c"
                       PRIV_REQUIRES esp_hosted esp_event esp_timer esp_app_format bootloader_support
                       EMBED_FILES "${FIRMWARE}")

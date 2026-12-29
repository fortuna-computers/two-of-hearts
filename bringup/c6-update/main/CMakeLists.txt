# The versions are the same, so the modes send always: "trial" the trial firmware, "usual" the usual
# one again, "old" the one of 2026-12-24, which divides the radio's time (kept by hand, not in git).
if(MODE STREQUAL "trial")
    set(FIRMWARE_BUILD "build-trial")
elseif(MODE STREQUAL "old")
    set(FIRMWARE_BUILD "build-old")
else()
    set(FIRMWARE_BUILD "build")
endif()
set(FIRMWARE "${CMAKE_CURRENT_LIST_DIR}/../../c6-firmware/${FIRMWARE_BUILD}/c6-firmware.bin")
if(NOT CMAKE_BUILD_EARLY_EXPANSION AND NOT EXISTS "${FIRMWARE}")
    message(FATAL_ERROR "The C6's firmware is not built. First: make build T=c6-firmware, with MODE=trial for that mode")
endif()

idf_component_register(SRCS "main.c" "image.c"
                       PRIV_REQUIRES esp_hosted esp_event esp_timer esp_app_format bootloader_support
                       EMBED_FILES "${FIRMWARE}")
if(MODE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FORCE_UPDATE=true)
endif()

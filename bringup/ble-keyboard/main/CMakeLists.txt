# MODE=signal only measures how strongly the keyboard is heard.
if(MODE STREQUAL "signal")
    set(SOURCES "signal.c" "link.c")
else()
    set(SOURCES "main.c" "link.c" "hid.c" "keys.c")
endif()
idf_component_register(SRCS ${SOURCES}
                       PRIV_REQUIRES bt esp_event esp_hosted esp_system esp_timer nvs_flash)

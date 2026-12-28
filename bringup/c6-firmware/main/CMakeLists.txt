# MODE=trial can change how the radio is shared.
if(MODE STREQUAL "trial")
    set(SOURCE "trial.c")
else()
    set(SOURCE "main.c")
endif()
idf_component_register(SRCS "${SOURCE}"
                    INCLUDE_DIRS "."
                    REQUIRES esp_hosted
                    PRIV_REQUIRES nvs_flash esp_wifi esp_coex)

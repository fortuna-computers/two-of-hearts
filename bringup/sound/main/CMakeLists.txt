idf_component_register(SRCS "main.c" "sound.c" "tones.c"
                       PRIV_REQUIRES esp_codec_dev esp_driver_i2s esp_driver_i2c esp_driver_gpio
                                     esp_timer)

# Reading keys out of a report was already tested with the Bluetooth keyboard.
set(KEYBOARD ../../ble-keyboard/main)

idf_component_register(SRCS "main.c" "usb_port.c" "hid.c" "mouse.c" "${KEYBOARD}/keys.c"
                       PRIV_INCLUDE_DIRS "." "${KEYBOARD}"
                       PRIV_REQUIRES esp_hal_usb esp_timer)

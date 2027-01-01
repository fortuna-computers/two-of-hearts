/* The Nano's drivers, each starts after the one it uses, and otherwise in this order. */
#include "bt.h"
#include "c6.h"
#include "nano.h"
#include "sd.h"
#include "usb.h"
#include "wifi.h"

Driver *const platform_drivers[] = {
    &i2c_bus_driver.common,
    &sound_driver.common,
    &rtc_driver.common,
    &nvram_driver.common,
    &graphics_driver.common, /* before the network and the radio, which leave little internal memory */
    &network_driver.common, /* before c6, whose library uses the same event loop of IDF */
    &usb_driver,
    &usb_keyboard_driver.common,
    &usb_mouse_driver.common,
    &sd_driver.common, /* before c6, so that it has created the SDMMC controller */
    &c6_driver,
    &bt_driver.common,
    &bt_keyboard_driver.common,
    &wifi_driver.common,
    NULL,
};

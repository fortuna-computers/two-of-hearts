/* The emulator's drivers, in any order. */
#include "driver.h"
#include "pc.h"

Driver *const platform_drivers[] = {
    &graphics_driver.common,
    &keyboard_driver.common,
    &mouse_driver.common,
    &rtc_driver.common,
    &nvram_driver.common,
    &sound_driver.common,
    &disk_driver.common,
    &network_driver.common,
    &wifi_driver.common,
    &bt_driver.common,
    NULL,
};

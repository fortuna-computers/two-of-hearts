/* The emulator's drivers, in the order they start. */
#include "driver.h"
#include "pc.h"

Driver *const platform_drivers[] = {
    &screen_driver.common,
    &keyboard_driver.common,
    &mouse_driver.common,
    &rtc_driver.common,
    &nvram_driver.common,
    &sound_driver.common,
    &disk_driver.common,
    &network_driver.common,
    &wifi_driver.common,
    &bluetooth_driver.common,
    NULL,
};

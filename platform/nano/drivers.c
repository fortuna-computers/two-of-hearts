/* The Nano's drivers, in the order they start. */
#include "c6.h"
#include "nano.h"
#include "usb.h"

Driver *const platform_drivers[] = {
    &i2c_bus_driver.common,
    &rtc_driver.common,
    &nvram_driver.common,
    &usb_driver,
    &c6_driver,
    NULL,
};

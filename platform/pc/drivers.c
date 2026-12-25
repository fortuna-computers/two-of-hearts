/* The emulator's drivers, in the order they start. */
#include "driver.h"
#include "pc.h"

Driver *const platform_drivers[] = {
    &screen_driver.common,
    NULL,
};

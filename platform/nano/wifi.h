/* Wi-Fi, over the ESP32-C6: the driver wifi.
 * Full description: doc/internals/nano.md "Wi-Fi" */
#ifndef WIFI_H
#define WIFI_H

#include "devices/wifi.h"

extern WifiDriver wifi_driver;

/* Once, before drivers_start. */
void wifi_init(void);

/* The driver c6 calls it when c6_ready() becomes true. */
void wifi_c6_ready(void);

#endif

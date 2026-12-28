/* The link to the ESP32-C6, the chip with the radio, for the drivers of Bluetooth and Wi-Fi.
 * Full description: doc/internals/nano.md "The C6" */
#ifndef C6_H
#define C6_H

#include <stdbool.h>

#include "driver.h"

extern Driver c6_driver; /* no devices of its own */

/* Once, before drivers_start. */
void c6_init(void);

/* The C6 can be used. False during the first two seconds after a start, and for as long as it has
 * the wrong firmware. */
bool c6_ready(void);

/* For the test only: while it is held, the C6 is in reset and answers nothing, whatever the library
 * does with the pin. */
void c6_hold_reset(bool hold);

#endif

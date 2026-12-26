/* Keyboards: which key moved, not what is printed on it.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_KEYBOARD_H
#define DEVICES_KEYBOARD_H

#include "driver.h"

enum { LIGHT_NUM_LOCK = 1, LIGHT_CAPS_LOCK = 2, LIGHT_SCROLL_LOCK = 4 };

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*set_lights)(Device *, unsigned lights);
} KeyboardDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*key_event)(Device *, uint16_t key, bool pressed);
} KeyboardEvents;

/* ---- Calls: from the module to the driver ---- */

/* Turns the keyboard's lights on or off: the sum of the LIGHT_ values that should be on.
 * A keyboard without lights returns ERROR_NOT_SUPPORTED. */
static inline Error keyboard_set_lights(Device *d, unsigned lights)
{
    return DEVICE_CALL(KeyboardDriver, d, set_lights, (d, lights));
}

/* ---- Events: from the driver to the module, possibly in an interrupt ---- */

/* A key went down or up. `key` is its number in the USB standard (HID), which depends on its
 * position and not on what is printed on it: 4 is the key next to Caps Lock. Sent only when the
 * key really changes, never repeated while held. Ignore the release of a key that you didn't see
 * pressed: somebody else had the keyboard then. */
static inline void keyboard_key_event(Device *d, uint16_t key, bool pressed)
{
    DEVICE_EVENT(KeyboardEvents, d, key_event, (d, key, pressed));
}

#endif

/* A keyboard with no keys, which only exists: for the module bluetooth, which searches for one if there is none. */
#ifndef BLUETOOTH_KEYBOARD_H
#define BLUETOOTH_KEYBOARD_H

#include "devices/keyboard.h"
#include "test.h"

static bool has_keyboard; /* also set before the drivers start */
static Device *fake_keyboard;

static inline Error start_fake_keyboard(void);
static inline void stop_fake_keyboard(void) {}

static inline Error set_no_lights(Device *d, unsigned lights)
{
    (void)d, (void)lights;
    return OK;
}

static KeyboardDriver fake_keyboard_driver = {
    .common = { .part = { .name = "keys" }, .type = "keyboard", .start = start_fake_keyboard,
                .stop = stop_fake_keyboard },
    .set_lights = set_no_lights,
};

static inline Error start_fake_keyboard(void)
{
    fake_keyboard = has_keyboard ? device_add(&fake_keyboard_driver.common, "keys", NULL) : NULL;
    return OK;
}

static inline void plug_keyboard(bool in)
{
    if (in == has_keyboard)
        return;
    has_keyboard = in;
    if (in)
        fake_keyboard = device_add(&fake_keyboard_driver.common, "keys", NULL);
    else
        device_remove(fake_keyboard);
    CHECK(device_exists("keyboard") == in);
}

#endif

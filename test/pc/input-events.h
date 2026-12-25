/* A module for the keyboard and the mouse that writes down their events, for the tests. */
#ifndef INPUT_EVENTS_H
#define INPUT_EVENTS_H

#include <string.h>

#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "test.h"

static Lock events_lock;
static char events_text[4096];
static Device *keyboard, *mouse;
static void (*on_key)(uint16_t key); /* also called for each key that goes down */

#define WRITE_DOWN(...)                                                        \
    do {                                                                       \
        lock(&events_lock);                                                    \
        size_t used = strlen(events_text);                                     \
        snprintf(events_text + used, sizeof events_text - used, __VA_ARGS__);  \
        unlock(&events_lock);                                                  \
    } while (0)

static void key_event(Device *d, uint16_t key, bool pressed)
{
    CHECK(d == keyboard);
    WRITE_DOWN("key %d %s\n", key, pressed ? "down" : "up");
    if (pressed && on_key)
        on_key(key);
}

static void move_event(Device *d, int x, int y)
{
    CHECK(d == mouse);
    WRITE_DOWN("move %d %d\n", x, y);
}

static void button_event(Device *d, unsigned button, bool pressed)
{
    CHECK(d == mouse);
    WRITE_DOWN("button %u %s\n", button, pressed ? "down" : "up");
}

static void wheel_event(Device *d, int steps)
{
    CHECK(d == mouse);
    WRITE_DOWN("wheel %d\n", steps);
}

static void keyboard_added(Device *d) { keyboard = d; }
static void mouse_added(Device *d) { mouse = d; }
static void removed(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
}

static KeyboardEvents keyboard_events = {
    .common = { DEVICE_KEYBOARD, keyboard_added, removed },
    .key_event = key_event,
};
static MouseEvents mouse_events = {
    .common = { DEVICE_MOUSE, mouse_added, removed },
    .move_event = move_event,
    .button_event = button_event,
    .wheel_event = wheel_event,
};

static void input_events_start(void)
{
    lock_init(&events_lock);
    events_register(&keyboard_events.common);
    events_register(&mouse_events.common);
    drivers_start(platform_drivers);
}

/* Exactly these events since the last call. */
static void check_events(const char *file, int line, const char *wanted)
{
    lock(&events_lock);
    bool good = strcmp(events_text, wanted) == 0;
    if (!good) {
        test_print("events:\n");
        test_print(events_text);
    }
    events_text[0] = '\0';
    unlock(&events_lock);
    test_check(good, file, line, wanted);
}
#define CHECK_EVENTS(wanted) check_events(__FILE__, __LINE__, wanted)

#endif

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
static Device *paired_keyboard, *paired_mouse; /* their events start with "paired " */
static void (*on_key)(uint16_t key); /* also called for each key that goes down */

#define WRITE_DOWN(...)                                                        \
    do {                                                                       \
        lock(&events_lock);                                                    \
        size_t used = strlen(events_text);                                     \
        snprintf(events_text + used, sizeof events_text - used, __VA_ARGS__);  \
        unlock(&events_lock);                                                  \
    } while (0)

static Device *simple_keyboard; /* the paired one on which nothing types */

/* "" for the PC's, "paired " for the other; any other device fails. */
static const char *which(Device *d, Device *pc, Device *paired)
{
    CHECK(d == pc || d == paired);
    return d == paired ? "paired " : "";
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    WRITE_DOWN("%skey %d %s\n", which(d, keyboard, paired_keyboard), key, pressed ? "down" : "up");
    if (pressed && on_key)
        on_key(key);
}

static void move_event(Device *d, int x, int y)
{
    WRITE_DOWN("%smove %d %d\n", which(d, mouse, paired_mouse), x, y);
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

static bool is_paired(Device *d)
{
    return strncmp(d->name, "Test", 4) == 0;
}

/* events_lock covers the writes, so that a test can ask whether a paired one is there while a
 * driver's thread adds or removes it. */
static void set_pointer(Device **pointer, Device *d)
{
    lock(&events_lock);
    *pointer = d;
    unlock(&events_lock);
}

static Device **pointer_of(Device *d)
{
    if (d->driver->type == DEVICE_MOUSE)
        return is_paired(d) ? &paired_mouse : &mouse;
    if (strcmp(d->name, "Test simple keyboard") == 0)
        return &simple_keyboard;
    return is_paired(d) ? &paired_keyboard : &keyboard;
}

static void added(Device *d) { set_pointer(pointer_of(d), d); }
static void removed(Device *d, bool restarting)
{
    (void)restarting;
    if (is_paired(d))
        set_pointer(pointer_of(d), NULL);
}

static inline bool is_there(Device *const *pointer)
{
    lock(&events_lock);
    bool there = *pointer != NULL;
    unlock(&events_lock);
    return there;
}

static KeyboardEvents keyboard_events = {
    .common = { DEVICE_KEYBOARD, added, removed },
    .key_event = key_event,
};
static MouseEvents mouse_events = {
    .common = { DEVICE_MOUSE, added, removed },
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

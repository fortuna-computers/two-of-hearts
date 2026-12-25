/* The emulator's keyboard and mouse. They always exist; the window, or a test, moves them. */
#include "devices/keyboard.h"
#include "devices/mouse.h"

#include <string.h>

#include "pc.h"
#include "platform.h"

/* USB's numbers for keys. The first ones are errors, not keys. */
#define FIRST_KEY 4
#define LAST_KEY 231
#define BUTTONS 32

/* Covers all below but the lights. Held during the events, so that the device can't go away in
 * the middle of one. The calls to the drivers don't take it: a module may make them with a lock
 * that its event functions also take. */
static Lock input_lock;
static Device *keyboard, *mouse; /* NULL while the driver is stopped */
static bool held_keys[LAST_KEY + 1];
static bool held_buttons[BUTTONS + 1]; /* from 1 */
static atomic_uint lights;

void input_init(void)
{
    lock_init(&input_lock);
}

/* ---- For the window and the tests ---- */

/* With the lock held, as the next one. */
static void change_key(uint16_t key, bool pressed)
{
    if (!keyboard || held_keys[key] == pressed)
        return;
    held_keys[key] = pressed;
    keyboard_key_event(keyboard, key, pressed);
}

static void change_button(unsigned button, bool pressed)
{
    if (!mouse || held_buttons[button] == pressed)
        return;
    held_buttons[button] = pressed;
    mouse_button_event(mouse, button, pressed);
}

void input_key(unsigned key, bool pressed)
{
    if (key < FIRST_KEY || key > LAST_KEY)
        return;
    lock(&input_lock);
    change_key((uint16_t)key, pressed);
    unlock(&input_lock);
}

void input_mouse_button(unsigned button, bool pressed)
{
    if (button < 1 || button > BUTTONS)
        return;
    lock(&input_lock);
    change_button(button, pressed);
    unlock(&input_lock);
}

void input_release_all(void)
{
    lock(&input_lock);
    for (uint16_t key = FIRST_KEY; key <= LAST_KEY; key++)
        change_key(key, false);
    for (unsigned button = 1; button <= BUTTONS; button++)
        change_button(button, false);
    unlock(&input_lock);
}

void input_mouse_move(int x, int y)
{
    lock(&input_lock);
    if (mouse && (x != 0 || y != 0))
        mouse_move_event(mouse, x, y);
    unlock(&input_lock);
}

void input_mouse_wheel(int steps)
{
    lock(&input_lock);
    if (mouse && steps != 0)
        mouse_wheel_event(mouse, steps);
    unlock(&input_lock);
}

unsigned input_lights(void)
{
    return atomic_load(&lights);
}

/* ---- The drivers ---- */

static Error set_lights(Device *d, unsigned wanted)
{
    (void)d;
    if (wanted & ~(unsigned)(LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK))
        return ERROR_BAD_REQUEST;
    atomic_store(&lights, wanted);
    return OK;
}

static void stop_keyboard(void)
{
    /* What is held is forgotten: releasing it is the module's work. */
    lock(&input_lock);
    keyboard = NULL;
    memset(held_keys, 0, sizeof held_keys);
    unlock(&input_lock);
    atomic_store(&lights, 0);
}

static void stop_mouse(void)
{
    lock(&input_lock);
    mouse = NULL;
    memset(held_buttons, 0, sizeof held_buttons);
    unlock(&input_lock);
}

static Error add(Driver *driver, const char *name, Device **device)
{
    Device *d = device_add(driver, name, NULL);

    if (!d)
        return ERROR_NO_MEMORY;
    lock(&input_lock);
    *device = d;
    unlock(&input_lock);
    return OK;
}

static Error start_keyboard(void)
{
    return add(&keyboard_driver.common, "PC keyboard", &keyboard);
}

static Error start_mouse(void)
{
    return add(&mouse_driver.common, "PC mouse", &mouse);
}

KeyboardDriver keyboard_driver = {
    .common = { .name = "keyboard", .type = DEVICE_KEYBOARD, .start = start_keyboard,
                .stop = stop_keyboard },
    .set_lights = set_lights,
};

MouseDriver mouse_driver = {
    .common = { .name = "mouse", .type = DEVICE_MOUSE, .start = start_mouse,
                .stop = stop_mouse },
};

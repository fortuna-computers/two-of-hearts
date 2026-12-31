/* The emulator's keyboards and mice. The PC's always exist, and the window or a test moves them.
 * The paired ones are there while bt.c has them connected, and only tests move them. */
#include "devices/keyboard.h"
#include "devices/mouse.h"

#include <string.h>

#include "pc.h"
#include "platform.h"

/* USB's numbers for keys. The first ones are errors, not keys. */
#define FIRST_KEY 4
#define LAST_KEY 231
#define BUTTONS 32

/* Indexes of the two tables below. */
enum { PC, PAIRED, MICE, SIMPLE = MICE, KEYBOARDS };

/* `connected` is whether there is one; `device` is NULL also while the driver is stopped. */
typedef struct {
    const char *name;
    bool connected;
    Device *device;
    bool held_keys[LAST_KEY + 1];
    atomic_uint lights;
} Keyboard;

typedef struct {
    const char *name;
    bool connected;
    Device *device;
    bool held_buttons[BUTTONS + 1]; /* from 1 */
} Mouse;

static Keyboard keyboards[KEYBOARDS] = { { .name = "PC keyboard", .connected = true },
                                         { .name = "Test keyboard" },
                                         { .name = "Test simple keyboard" } };
static Mouse mice[MICE] = { { .name = "PC mouse", .connected = true }, { .name = "Test mouse" } };

/* Who adds and removes devices: held during the whole of each start, stop and connect, or the
 * common part and a disconnection could both remove one. Covers `connected` and the two
 * `started`. Taken before input_lock. No call to a driver takes it, since added_event may make
 * one. */
static Lock connection_lock;
static bool keyboard_started, mouse_started;

/* Covers the devices and what is held. Held during the events, so that the device can't go away
 * in the middle of one, and never during device_add or device_remove. The calls to the drivers
 * don't take it: a module may make them with a lock that its event functions also take. */
static Lock input_lock;

void input_init(void)
{
    lock_init(&connection_lock);
    lock_init(&input_lock);
}

void input_leave_out_keyboard(void)
{
    keyboards[PC].connected = false;
}

/* ---- For the window, Bluetooth and the tests ---- */

/* With input_lock held, as the next one. */
static void change_key(Keyboard *k, uint16_t key, bool pressed)
{
    if (!k->device || k->held_keys[key] == pressed)
        return;
    k->held_keys[key] = pressed;
    keyboard_key_event(k->device, key, pressed);
}

static void change_button(Mouse *m, unsigned button, bool pressed)
{
    if (!m->device || m->held_buttons[button] == pressed)
        return;
    m->held_buttons[button] = pressed;
    mouse_button_event(m->device, button, pressed);
}

static void press(Keyboard *k, unsigned key, bool pressed)
{
    if (key < FIRST_KEY || key > LAST_KEY)
        return;
    lock(&input_lock);
    change_key(k, (uint16_t)key, pressed);
    unlock(&input_lock);
}

static void move(Mouse *m, int x, int y)
{
    lock(&input_lock);
    if (m->device && (x != 0 || y != 0))
        mouse_move_event(m->device, x, y);
    unlock(&input_lock);
}

void input_key(unsigned key, bool pressed)
{
    press(&keyboards[PC], key, pressed);
}

void input_paired_key(unsigned key, bool pressed)
{
    press(&keyboards[PAIRED], key, pressed);
}

void input_mouse_button(unsigned button, bool pressed)
{
    if (button < 1 || button > BUTTONS)
        return;
    lock(&input_lock);
    change_button(&mice[PC], button, pressed);
    unlock(&input_lock);
}

void input_release_all(void)
{
    lock(&input_lock);
    for (uint16_t key = FIRST_KEY; key <= LAST_KEY; key++)
        change_key(&keyboards[PC], key, false);
    for (unsigned button = 1; button <= BUTTONS; button++)
        change_button(&mice[PC], button, false);
    unlock(&input_lock);
}

void input_mouse_move(int x, int y)
{
    move(&mice[PC], x, y);
}

void input_paired_mouse_move(int x, int y)
{
    move(&mice[PAIRED], x, y);
}

void input_mouse_wheel(int steps)
{
    lock(&input_lock);
    if (mice[PC].device && steps != 0)
        mouse_wheel_event(mice[PC].device, steps);
    unlock(&input_lock);
}

unsigned input_lights(void)
{
    return atomic_load(&keyboards[PC].lights);
}

/* ---- Adding and removing. With connection_lock held ---- */

static Error add_keyboard(Keyboard *k)
{
    Device *d = device_add(&keyboard_driver.common, k->name, k);

    if (!d)
        return ERROR_NO_MEMORY;
    lock(&input_lock);
    k->device = d;
    unlock(&input_lock);
    return OK;
}

static Error add_mouse(Mouse *m)
{
    Device *d = device_add(&mouse_driver.common, m->name, m);

    if (!d)
        return ERROR_NO_MEMORY;
    lock(&input_lock);
    m->device = d;
    unlock(&input_lock);
    return OK;
}

/* What is held is forgotten: releasing it is the module's work. Both give the device that was
 * there, or NULL, which the caller removes unless the common part will. */
static Device *forget_keyboard(Keyboard *k)
{
    lock(&input_lock);
    Device *d = k->device;
    k->device = NULL;
    memset(k->held_keys, 0, sizeof k->held_keys);
    unlock(&input_lock);
    atomic_store(&k->lights, 0);
    return d;
}

static Device *forget_mouse(Mouse *m)
{
    lock(&input_lock);
    Device *d = m->device;
    m->device = NULL;
    memset(m->held_buttons, 0, sizeof m->held_buttons);
    unlock(&input_lock);
    return d;
}

/* ---- Connecting ---- */

static void connect_keyboard(Keyboard *k, bool connected)
{
    lock(&connection_lock);
    if (k->connected != connected) {
        k->connected = connected;
        if (!connected) {
            Device *d = forget_keyboard(k);
            if (d)
                device_remove(d);
        } else if (keyboard_started) {
            add_keyboard(k); /* without memory there is none, and device_add says so */
        }
    }
    unlock(&connection_lock);
}

void input_connect_paired_keyboard(bool connected)
{
    connect_keyboard(&keyboards[PAIRED], connected);
}

void input_connect_simple_keyboard(bool connected)
{
    connect_keyboard(&keyboards[SIMPLE], connected);
}

void input_connect_paired_mouse(bool connected)
{
    Mouse *m = &mice[PAIRED];

    lock(&connection_lock);
    if (m->connected != connected) {
        m->connected = connected;
        if (!connected) {
            Device *d = forget_mouse(m);
            if (d)
                device_remove(d);
        } else if (mouse_started) {
            add_mouse(m);
        }
    }
    unlock(&connection_lock);
}

/* ---- The drivers ---- */

static Error set_lights(Device *d, unsigned wanted)
{
    Keyboard *k = d->driver_data;

    if (wanted & ~(unsigned)(LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK))
        return ERROR_BAD_REQUEST;
    atomic_store(&k->lights, wanted);
    return OK;
}

static Error start_keyboard(void)
{
    Error e = OK;

    lock(&connection_lock);
    for (int i = 0; i < KEYBOARDS && e == OK; i++)
        if (keyboards[i].connected)
            e = add_keyboard(&keyboards[i]);
    keyboard_started = e == OK;
    if (e != OK) /* leaves everything as before */
        for (int i = 0; i < KEYBOARDS; i++) {
            Device *d = forget_keyboard(&keyboards[i]);
            if (d)
                device_remove(d);
        }
    unlock(&connection_lock);
    return e;
}

static Error start_mouse(void)
{
    Error e = OK;

    lock(&connection_lock);
    for (int i = 0; i < MICE && e == OK; i++)
        if (mice[i].connected)
            e = add_mouse(&mice[i]);
    mouse_started = e == OK;
    if (e != OK)
        for (int i = 0; i < MICE; i++) {
            Device *d = forget_mouse(&mice[i]);
            if (d)
                device_remove(d);
        }
    unlock(&connection_lock);
    return e;
}

static void stop_keyboard(void)
{
    lock(&connection_lock);
    keyboard_started = false;
    for (int i = 0; i < KEYBOARDS; i++)
        forget_keyboard(&keyboards[i]);
    unlock(&connection_lock);
}

static void stop_mouse(void)
{
    lock(&connection_lock);
    mouse_started = false;
    for (int i = 0; i < MICE; i++)
        forget_mouse(&mice[i]);
    unlock(&connection_lock);
}

KeyboardDriver keyboard_driver = {
    .common = { .part = { .name = "keyboard" }, .type = "keyboard", .start = start_keyboard,
                .stop = stop_keyboard },
    .set_lights = set_lights,
};

MouseDriver mouse_driver = {
    .common = { .part = { .name = "mouse" }, .type = "mouse", .start = start_mouse,
                .stop = stop_mouse },
};

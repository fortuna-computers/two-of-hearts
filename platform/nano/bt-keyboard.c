/* The driver bt_keyboard: the paired keyboards that bt has connected and read. */
#include "bt.h"
#include "hid-keyboard.h"
#include "platform.h"

typedef struct {
    BtHid hid; /* 0: none */
    Device *device;
    HidKeyboard held;
} Keyboard;

/* Who adds and removes devices: held during the whole of each start, stop, came and gone, or the common part and
 * a lost connection could both remove one. Taken before keyboards_lock. set_lights doesn't take it, since a
 * module may call it when it hears of a new keyboard. */
static Lock changes_lock;
static bool started;
static Error start_error;

/* Covers the keyboards. Held during the events, so that the device can't go away in the middle of one, and never
 * during device_add, device_remove or a request. */
static Lock keyboards_lock;
static Keyboard keyboards[BT_CONNECTED_MAX];

void bt_keyboard_init(void)
{
    lock_init(&changes_lock);
    lock_init(&keyboards_lock);
}

/* 0 finds a free one. With one of the locks. */
static Keyboard *find(BtHid hid)
{
    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        if (keyboards[i].hid == hid)
            return &keyboards[i];
    return NULL;
}

/* ---- Adding and removing. With changes_lock ---- */

static void add(BtHid hid, const char *name, const uint8_t *description, size_t length)
{
    Keyboard new = { .hid = hid };
    Keyboard *k = find(0);

    if (find(hid) || !k) /* start has already added it. There is room for all that can be connected */
        return;
    hid_keyboard_find_layout(&new.held, description, length);
    /* The number, and not the Keyboard, which could be another one's by the time of a call. */
    new.device = device_add(&bt_keyboard_driver.common, name[0] ? name : "Bluetooth keyboard",
                            (void *)(uintptr_t)hid);
    if (!new.device) {
        start_error = ERROR_NO_MEMORY;
        return;
    }
    lock(&keyboards_lock);
    *k = new;
    unlock(&keyboards_lock);
}

/* Gives its device. Releasing the keys is the module's work. */
static Device *forget(Keyboard *k)
{
    lock(&keyboards_lock);
    Device *d = k->device;
    *k = (Keyboard){ 0 };
    unlock(&keyboards_lock);
    return d;
}

/* ---- Called by bt-hid.c ---- */

void bt_keyboard_came(BtHid hid, const char *name, const uint8_t *description, size_t length)
{
    lock(&changes_lock);
    if (started)
        add(hid, name, description, length);
    unlock(&changes_lock);
}

void bt_keyboard_gone(BtHid hid)
{
    lock(&changes_lock);
    Keyboard *k = find(hid);
    if (k)
        device_remove(forget(k));
    unlock(&changes_lock);
}

void bt_keyboard_report(BtHid hid, uint8_t number, const uint8_t *report, size_t length)
{
    lock(&keyboards_lock);
    Keyboard *k = find(hid);
    if (k && k->held.report_id == number)
        hid_keyboard_report(&k->held, k->device, report, length);
    unlock(&keyboards_lock);
}

/* ---- The driver ---- */

static Error start(void)
{
    lock(&changes_lock);
    start_error = OK;
    bt_hid_each(BT_KEYBOARD, add);
    Error e = start_error;
    started = e == OK;
    for (int i = 0; !started && i < BT_CONNECTED_MAX; i++) /* leaves everything as before */
        if (keyboards[i].hid)
            device_remove(forget(&keyboards[i]));
    unlock(&changes_lock);
    return e;
}

/* The common part removes the devices. The keyboards stay connected. */
static void stop(void)
{
    lock(&changes_lock);
    started = false;
    for (int i = 0; i < BT_CONNECTED_MAX; i++)
        forget(&keyboards[i]);
    unlock(&changes_lock);
}

static Error set_lights(Device *d, unsigned lights)
{
    if (lights & ~(unsigned)(LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK))
        return ERROR_BAD_REQUEST;
    return bt_set_lights((BtHid)(uintptr_t)d->driver_data, lights);
}

KeyboardDriver bt_keyboard_driver = {
    .common = { .part = { .name = "bt_keyboard" }, .type = "keyboard", .uses = &bt_driver.common,
                .start = start, .stop = stop },
    .set_lights = set_lights,
};

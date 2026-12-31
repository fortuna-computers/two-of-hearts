/* The driver usb_keyboard: the keyboards that usb finds. They use the boot protocol: 8 bytes, at
 * most 6 keys at once besides the modifiers. */
#include "hid-keyboard.h"
#include "platform.h"
#include "usb.h"

typedef struct {
    UsbInterface interface; /* 0: none */
    Device *device;
    HidKeyboard held;
} Keyboard;

/* Covers the keyboards. Held during the events, so that the device can't go away in the middle of
 * one, and never during device_add, device_remove or a call to usb. */
static Lock keyboards_lock;
static Keyboard keyboards[USB_INTERFACES_MAX]; /* room for all that usb has */

/* Only for the thread usb. */
static bool started;
static Error start_error;

void usb_keyboard_init(void)
{
    lock_init(&keyboards_lock);
}

/* 0 finds a free one. With keyboards_lock held. */
static Keyboard *find(UsbInterface interface)
{
    for (int i = 0; i < USB_INTERFACES_MAX; i++)
        if (keyboards[i].interface == interface)
            return &keyboards[i];
    return NULL;
}

/* Gives its device, or NULL if it wasn't there. Releasing the keys is the module's work. */
static Device *forget(UsbInterface interface)
{
    Device *d = NULL;

    lock(&keyboards_lock);
    Keyboard *k = find(interface);
    if (k) {
        d = k->device;
        *k = (Keyboard){ 0 };
    }
    unlock(&keyboards_lock);
    return d;
}

/* ---- Called by usb ---- */

void usb_keyboard_added(UsbInterface interface, const char *name)
{
    if (!started)
        return;
    /* The number, and not a Keyboard, which could be another one's by the time of a call. */
    Device *d = device_add(&usb_keyboard_driver.common, name, (void *)(uintptr_t)interface);
    if (!d) {
        start_error = ERROR_NO_MEMORY;
        return;
    }
    lock(&keyboards_lock);
    Keyboard *k = find(0);
    *k = (Keyboard){ .interface = interface, .device = d };
    hid_keyboard_boot(&k->held);
    unlock(&keyboards_lock);
    usb_reports_start(interface);
}

void usb_keyboard_gone(UsbInterface interface)
{
    Device *d = forget(interface);

    if (d)
        device_remove(d);
}

void usb_keyboard_report(UsbInterface interface, const uint8_t *report, size_t length)
{
    lock(&keyboards_lock);
    Keyboard *k = find(interface);
    if (k)
        hid_keyboard_report(&k->held, k->device, report, length);
    unlock(&keyboards_lock);
}

/* ---- The driver ---- */

/* The common part removes the device. */
static void stop_one(UsbInterface interface, const char *name)
{
    (void)name;
    forget(interface);
    usb_reports_stop(interface);
}

static void stop_all(void)
{
    started = false;
    usb_each(USB_KEYBOARD, stop_one);
}

static void start_all(void)
{
    started = true;
    start_error = OK;
    usb_each(USB_KEYBOARD, usb_keyboard_added);
    if (start_error != OK)
        stop_all();
}

/* Doesn't wait for those that usb is still finding. */
static Error start(void)
{
    Error e = usb_do(start_all);

    return e == OK ? start_error : e;
}

static void stop(void)
{
    usb_do(stop_all);
}

static Error set_lights(Device *d, unsigned lights)
{
    if (lights & ~(unsigned)(LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK))
        return ERROR_BAD_REQUEST;
    return usb_set_lights((UsbInterface)(uintptr_t)d->driver_data, lights);
}

KeyboardDriver usb_keyboard_driver = {
    .common = { .part = { .name = "usb_keyboard" }, .type = "keyboard", .uses = &usb_driver,
                .start = start, .stop = stop },
    .set_lights = set_lights,
};

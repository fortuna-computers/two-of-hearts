/* The driver usb_mouse: the mice that usb finds. Each describes its own reports. It works as
 * usb-keyboard.c. */
#include "hid-mouse.h"
#include "log.h"
#include "platform.h"
#include "usb.h"

typedef struct {
    UsbInterface interface; /* 0: none */
    Device *device;
    HidMouse held;
} Mouse;

/* Covers the mice. Held during the events, so that the device can't go away in the middle of one,
 * and never during device_add, device_remove or a call to usb. */
static Lock mice_lock;
static Mouse mice[USB_INTERFACES_MAX]; /* room for all that usb has */

/* Only for the thread usb. */
static bool started;
static Error start_error;

void usb_mouse_init(void)
{
    lock_init(&mice_lock);
}

/* 0 finds a free one. With mice_lock held. */
static Mouse *find(UsbInterface interface)
{
    for (int i = 0; i < USB_INTERFACES_MAX; i++)
        if (mice[i].interface == interface)
            return &mice[i];
    return NULL;
}

/* Gives its device, or NULL if it wasn't there. Releasing the buttons is the module's work. */
static Device *forget(UsbInterface interface)
{
    Device *d = NULL;

    lock(&mice_lock);
    Mouse *m = find(interface);
    if (m) {
        d = m->device;
        *m = (Mouse){ 0 };
    }
    unlock(&mice_lock);
    return d;
}

/* ---- Called by usb ---- */

void usb_mouse_added(UsbInterface interface, const char *name)
{
    HidMouse layout;
    size_t length;

    if (!started)
        return;
    const uint8_t *description = usb_description(interface, &length);
    if (!description || !hid_mouse_find_layout(&layout, description, length)) {
        log_error("usb_mouse", "ignored %s: its reports aren't those of a mouse", name);
        return;
    }
    Device *d = device_add(&usb_mouse_driver.common, name, (void *)(uintptr_t)interface);
    if (!d) {
        start_error = ERROR_NO_MEMORY;
        return;
    }
    lock(&mice_lock);
    *find(0) = (Mouse){ .interface = interface, .device = d, .held = layout };
    unlock(&mice_lock);
    usb_reports_start(interface);
}

void usb_mouse_gone(UsbInterface interface)
{
    Device *d = forget(interface);

    if (d)
        device_remove(d);
}

void usb_mouse_report(UsbInterface interface, const uint8_t *report, size_t length)
{
    lock(&mice_lock);
    Mouse *m = find(interface);
    if (m)
        hid_mouse_report(&m->held, m->device, report, length);
    unlock(&mice_lock);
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
    usb_each(USB_MOUSE, stop_one);
}

static void start_all(void)
{
    started = true;
    start_error = OK;
    usb_each(USB_MOUSE, usb_mouse_added);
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

MouseDriver usb_mouse_driver = {
    .common = { .part = { .name = "usb_mouse" }, .type = "mouse", .uses = &usb_driver,
                .start = start, .stop = stop },
};

/* The USB-A port: the driver usb, the two on top of it, usb_keyboard and usb_mouse, and what they
 * share. Every thread and interrupt here is on core 0.
 * Full description: doc/internals/nano.md "USB" */
#ifndef USB_H
#define USB_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "devices/keyboard.h"
#include "devices/mouse.h"

extern Driver usb_driver; /* no devices of its own */

/* Once, before drivers_start. */
void usb_init(void);

/* One keyboard or mouse, from when it is plugged in until it leaves. A device that is both has
 * two. Never 0, and never used again for another one, so that who keeps it too long gets
 * ERROR_GONE. */
typedef unsigned UsbInterface;
#define USB_INTERFACES_MAX 16

typedef enum { USB_KEYBOARD, USB_MOUSE } UsbKind;

/* ---- For the two drivers on top. All that adds or removes their devices runs in the thread usb,
 * so it needs no lock, and a module may set the lights in its added_event ---- */

/* Runs it in the thread usb and waits for its end. That thread waits at most 5 s for each request
 * to a device. ERROR_GONE if usb isn't running. */
Error usb_do(void (*run)(void));

/* These four only in the thread usb. */

/* Calls it for each one that is there. */
void usb_each(UsbKind kind, void (*call)(UsbInterface, const char *name));

/* How a mouse describes its reports. Valid until it leaves. */
const uint8_t *usb_description(UsbInterface interface, size_t *length);

/* Its reports come, or stop coming, until the other one is called. Stopping also makes it work
 * again after a failed transfer. If the reports can't start, that is taken as a failed transfer. */
void usb_reports_start(UsbInterface interface);
void usb_reports_stop(UsbInterface interface);

/* The sum of the LIGHT_ values. From any thread but usb-hid; ends within 6 s. */
Error usb_set_lights(UsbInterface interface, unsigned lights);

/* For the tests: as if a transfer had failed. */
void usb_make_fault(UsbInterface interface);

/* ---- The two drivers, called by usb ---- */

extern KeyboardDriver usb_keyboard_driver;
extern MouseDriver usb_mouse_driver;

/* Once, before drivers_start. */
void usb_keyboard_init(void);
void usb_mouse_init(void);

/* In the thread usb. Without effect while the driver is stopped. */
void usb_keyboard_added(UsbInterface interface, const char *name);
void usb_mouse_added(UsbInterface interface, const char *name);
void usb_keyboard_gone(UsbInterface interface);
void usb_mouse_gone(UsbInterface interface);

/* In the thread usb-hid. */
void usb_keyboard_report(UsbInterface interface, const uint8_t *report, size_t length);
void usb_mouse_report(UsbInterface interface, const uint8_t *report, size_t length);

/* ---- usb-port.c: the port and Espressif's library. For usb.c only ---- */

/* The devices on the port, with the hubs. */
extern atomic_uint usb_devices;
/* How often the library cleared the bit that keeps the port at 12 Mbit/s, and it was set again. */
extern atomic_uint usb_speed_bit_lost;

/* Installs the library, with its thread. No device is seen before usb_port_power_on. After an
 * error of either one, usb_port_power_off and usb_port_uninstall clean up. */
Error usb_port_install(void);
Error usb_port_power_on(void);

/* These two return NULL, or the step that hadn't ended by the deadline. */

/* All devices go away, as if unplugged. */
const char *usb_port_power_off(uint64_t deadline_us);

/* When no client of the library is left. */
const char *usb_port_uninstall(uint64_t deadline_us);

/* Waits until another thread has set it to false. */
bool usb_wait_end(const atomic_bool *running, uint64_t deadline_us);

/* Logs it, unless it is ESP_OK (0). */
Error usb_error(const char *what, int esp_error);

#endif

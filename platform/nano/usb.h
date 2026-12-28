/* The USB-A port: the driver usb, and what it shares with usb-port.c. Every thread and interrupt
 * here is on core 0.
 * Full description: doc/internals/nano.md "USB" */
#ifndef USB_H
#define USB_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver.h"

extern Driver usb_driver; /* no devices of its own */

/* Once, before drivers_start. */
void usb_init(void);

/* One keyboard or mouse. A device that is both has two. */
typedef struct UsbInterface UsbInterface;

/* Its reports come, or stop coming, until the other one is called. Stopping also makes it work
 * again after a failed transfer. */
Error usb_reports_start(UsbInterface *interface);
Error usb_reports_stop(UsbInterface *interface);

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

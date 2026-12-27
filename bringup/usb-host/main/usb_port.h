// The USB-A port, kept at full speed: behind a high-speed hub the library refuses keyboards and mice.
#pragma once

#include <stdbool.h>

// Starts the library and powers the port. Every new device is printed. Call it on core 0.
bool usb_port_start(void);

int usb_port_devices(void);         // with the hubs
int usb_port_hubs(void);            // may be wrong for a moment while a device is arriving

// How often the library cleared the bit that keeps the port at full speed.
int usb_port_bit_losses(void);

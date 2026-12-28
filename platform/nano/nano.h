/* Shared by the files of platform/nano (and test/nano) only. */
#ifndef NANO_H
#define NANO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/i2c.h"
#include "devices/rtc.h"

/* All that comes before the kernel's first thread. Call it once, from app_main. */
void nano_init(void);

/* From then on an interrupt keeps up to 4 KB that arrived over the cable, for console_read, which
 * otherwise has only the 128 bytes of the port, and sends the packets of link_write. Call it once,
 * on core 0. */
void console_init(void);

/* From then on the button BOOT opens kshell. */
void button_init(void);

/* Finds the place of the image of /rom in the flash. Only at the start: it maps a part of the
 * flash for a moment (see rom.c). */
void rom_partition_find(void);

/* ---- The drivers, for the list in drivers.c and for those above them ---- */

extern I2cDriver i2c_bus_driver;
extern RtcDriver rtc_driver;

/* Once, before drivers_start. */
void i2c_bus_init(void);
void rtc_driver_init(void); /* IDF has an rtc_init */

/* i2c_exchange, for the drivers of the chips on the bus. From threads only; many at once take
 * turns. ERROR_GONE while i2c_bus is stopped. */
Error i2c_bus_exchange(uint8_t address, const void *out, size_t out_size, void *in,
                       size_t in_size);

/* ---- Threads and crashes ---- */

/* Frees the memory of the threads that have ended. */
void threads_free_ended(void);

/* The running thread, or "?" before FreeRTOS starts. Works in a crash. */
const char *running_thread_name(void);

/* True from the start of threads_freeze: no lock may be taken any more. */
bool threads_frozen(void);

/* Set by fault.c when a fault ends in a kernel crash: the registers at that moment (IDF's
 * RvExcFrame). Otherwise NULL. */
extern const void *fault_registers;

#endif

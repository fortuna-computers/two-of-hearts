/* Shared by the files of platform/nano (and test/nano) only. */
#ifndef NANO_H
#define NANO_H

#include <stdbool.h>

/* All that comes before the kernel's first thread. Call it once, from app_main. */
void nano_init(void);

/* From then on an interrupt keeps the last 4 KB that arrived over the cable, for console_read, which
 * otherwise has only the 128 bytes of the port. The driver `uart` turns it off while it runs, since
 * it needs the interrupt itself. Only from a thread on core 0. */
void console_receive_on(void);
void console_receive_off(void);

/* From then on the button BOOT opens kshell. */
void button_init(void);

/* Finds the place of the image of /rom in the flash. Only at the start: it maps a part of the
 * flash for a moment (see rom.c). */
void rom_partition_find(void);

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

/* Shared by the files of platform/pc (and test/pc) only. */
#ifndef PC_H
#define PC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "devices/screen.h"

/* As much as the Nano has, so that running out can be tested. */
#define MEMORY_MB 32

/* Before any other call: keeps what a restart needs and the start time. */
void system_init(char **argv);

/* A kernel crash if this thread holds an irq_lock. */
void check_no_irq_lock(const char *call);

/* Makes the folder if needed and locks it for this emulator. NULL is the default one.
 * Ends the program with a message if it can't. */
void folder_open(const char *path);
const char *folder_path(void);

/* Turns the processor's faults into kernel crashes. */
void fault_init(void);

/* Where this thread handles faults, since its own stack may be what ran out. NULL: nowhere. */
#define FAULT_STACK_SIZE (64 * 1024)
void fault_stack_set(void *stack);

/* The drivers, for the list in drivers.c. */
extern ScreenDriver screen_driver;

/* Before anything else of the screen. */
void screen_init(void);

/* What the screen shows now: three bytes per pixel (red, green, blue), without gaps. Free rgb
 * with free(). False if no mode has been set, or without memory. */
typedef struct {
    unsigned width, height;
    uint8_t *rgb;
} Snapshot;
bool screen_snapshot(Snapshot *out);

/* Saves screenshot.png in the emulator's folder, or screenshot.error, with the reason.
 * Each one replaces both. */
void screenshot_save(void);

#endif

// What can be seen of the signal at the pins, by a core that runs alone with its interrupts masked.
// Nothing here uses FreeRTOS or a lock; the printing goes to UART0 through the ROM.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "video.h"

// On the core that will run the checks, before the crash and with the video already started.
bool checks_init(void);

// Returns at the start of a VSYNC pulse. False if none comes.
bool wait_vsync(void);

void wait_us(uint32_t us);

// Makes the picture one color after the other, and looks at every color pin.
bool check_colors(const signal_t *signal, uint8_t *picture);

// Where the first line and the first column of the picture are, to less than a pixel, and with
// them the rates of the sync lines. `when` is for the text only.
bool check_place(const signal_t *signal, uint8_t *picture, const char *when);

// Checks check_place itself: a column drawn one pixel to the right must fail.
bool check_sees_shift(const signal_t *signal, uint8_t *picture);

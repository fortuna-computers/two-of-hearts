// The VGA lines: which pin is which, what each one sends, and whether they are wired right.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"

#define HSYNC_GPIO GPIO_NUM_5
#define VSYNC_GPIO GPIO_NUM_4

#define COLOR_LINES 12
#define ALL_LINES (COLOR_LINES + 2)

typedef struct {
    gpio_num_t gpio;
    const char *name;
    char group; // the lines of a group meet at one pin of the VGA connector
} line_t;

// Red, green and blue, each from bit 3 to bit 0; then the two sync lines.
extern const line_t lines[ALL_LINES];

// The bit of the pixel bus that each color line sends, or LINE_OFF.
#define LINE_OFF (-1)
typedef int8_t routing_t[COLOR_LINES];

void route_colors(const routing_t routing);

// The level of every GPIO, bit n for GPIO n.
uint64_t read_pins(void);

// Looks for shorts and, with the monitor's cable out, for open lines. The video must be off.
bool check_wiring(void);

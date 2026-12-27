// From the bytes of a mouse's reports to movement, buttons and wheel. Pure functions.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Where a value is in the report. No bits: the mouse doesn't have it.
typedef struct {
    uint16_t bit;
    uint8_t bits;
} mouse_field_t;

typedef struct {
    uint8_t report_id;                          // 0: the reports have no number
    mouse_field_t buttons;                      // one bit each
    mouse_field_t x, y, wheel;
} mouse_layout_t;

typedef struct {
    uint32_t buttons;                           // bit 0 is the left one, bit 1 the right one
    int x, y;                                   // positive: right, down
    int wheel;                                  // positive: up
} mouse_report_t;

// Finds the movement's report in a description. False if there is none, or if it uses what this
// simple reader doesn't know.
bool mouse_find_layout(const uint8_t *map, size_t length, mouse_layout_t *layout);

// False if the report is another one or too short.
bool mouse_read(const mouse_layout_t *layout, const uint8_t *report, size_t length,
                mouse_report_t *values);

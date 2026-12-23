// The test screens: what goes in the framebuffer and the colors of its indexes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "video.h"

typedef struct {
    const char *name;
    void (*draw)(uint8_t *fb);
    void (*make_palette)(uint16_t colors[PALETTE_SIZE]);
    bool animated; // the palette turns by one entry every frame
    void (*make_window)(uint16_t colors[PALETTE_SIZE]); // NULL for no window
} screen_t;

#define SCREEN_COUNT 4
extern const screen_t screens[SCREEN_COUNT];

void make_system_palette(uint16_t colors[PALETTE_SIZE]);
void make_hue_palette(uint16_t colors[PALETTE_SIZE]);

// Color ramps with a white line around the screen, where a shifted picture is easy to see.
extern const screen_t *const ramps_screen;

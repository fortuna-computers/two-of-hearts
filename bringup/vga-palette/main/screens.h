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
} screen_t;

#define SCREEN_COUNT 3
extern const screen_t screens[SCREEN_COUNT];

void make_system_palette(uint16_t colors[PALETTE_SIZE]);

// Pictures of palette indexes, one byte per pixel, and the colors to show them with.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "video.h"

typedef struct {
    uint8_t *pixels;
    int width, height;
} picture_t;

typedef struct {
    int x, y, w, h;
} rect_t;

// In PSRAM, aligned to the cache's lines. Prints the failure.
bool picture_alloc(picture_t *picture, int width, int height);

// The same seed gives the same noise; it can't be 0.
void picture_fill_with_noise(const picture_t *picture, uint32_t seed);

// The 6x6x6 cube, the grays it doesn't have, and black for the free entries.
void make_system_palette(uint16_t colors[PALETTE_SIZE]);

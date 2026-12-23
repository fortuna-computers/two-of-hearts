// The test pictures, drawn into a framebuffer of one byte per pixel.
#pragma once

#include <stdint.h>

#include "wiring.h"

#define SCREEN_W 800
#define SCREEN_H 600

// RGB332. The low lines repeat the high ones, so that full scale is full brightness.
extern const routing_t picture_routing;

typedef struct {
    const char *name;
    const int8_t *routing;
    void (*draw)(uint8_t *fb);
} screen_t;

#define SCREEN_COUNT 3
extern const screen_t screens[SCREEN_COUNT];

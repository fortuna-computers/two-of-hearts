// The test picture, drawn into a framebuffer of one byte per pixel.
#pragma once

#include <stdint.h>

#include "wiring.h"

// RGB332. The low lines repeat the high ones, so that full scale is full brightness.
extern const routing_t picture_routing;

// The number (0 to 9) tells the signals apart on the screen. The framebuffer must be black,
// and at least 848x480 for the parts not to overlap.
void draw_picture(uint8_t *fb, int width, int height, int number);

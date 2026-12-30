// The pages for the eye: texts in a grid, and a picture in the framebuffer.
#pragma once

#include <stdint.h>

#include "text.h"
#include "video.h"

// Each begins with its title, so that whoever looks knows which one it is.
void draw_full_page(text_t *text, const char *title);
void draw_colors(text_t *text, const char *title);
void draw_edge(text_t *text, const char *title);

// 16 steps of red, green, blue and gray, with a white line around them.
void draw_ramps(uint8_t *framebuffer, int width, int height);
void make_ramp_palette(uint16_t colors[PALETTE_SIZE]);

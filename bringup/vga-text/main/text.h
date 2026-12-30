// A grid of characters, and the lines of the picture made from it, without a framebuffer.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "font.h"

#define TEXT_COLORS 16
#define TEXT_CURSOR_PAPER 10
#define TEXT_CURSOR_INK 0

// Read by the video's interrupt while it changes, so it is written whole.
typedef struct {
    uint16_t shape; // the place in text_memory_t.shapes, not the character
    uint8_t ink, paper;
} cell_t;

typedef uint8_t shape_t[FONT_HEIGHT];

// Where the lines are made from: internal RAM or PSRAM.
typedef struct {
    cell_t *cells; // room for the largest grid
    shape_t *shapes;
} text_memory_t;

typedef struct {
    int width, height; // of the picture, in pixels
    int columns, rows;
    int left, top; // the border before the grid, in pixels
    cell_t *cells;
    const shape_t *shapes;
    bool cursor_visible;
    int cursor_column, cursor_row;
} text_t;

// 0x0RGB, in the ANSI order.
extern const uint16_t text_colors[TEXT_COLORS];

// Collects the font's characters. Before anything else here.
bool text_init(void);

// Room for a picture of up to width x height, with memory of these capabilities.
bool text_allocate(text_memory_t *memory, int width, int height, uint32_t capabilities);

// An empty grid for a picture of this size, with no cursor.
void text_open(text_t *text, const text_memory_t *memory, int width, int height);

void text_put(text_t *text, int column, int row, uint32_t character, int ink, int paper);

int text_shape_count(void);
uint32_t text_character(int shape);

// Line `y` of the picture: `width` pixels, at a whole word. Called from the video's interrupt.
void text_make_line(const text_t *text, int y, bool cursor_lit, uint16_t *out);

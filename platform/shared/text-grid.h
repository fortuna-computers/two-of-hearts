/* The grid of characters of the text mode of graphics, and the picture it makes, one line at a
 * time. For the drivers: it knows nothing of locks or of them. */
#ifndef SHARED_TEXT_GRID_H
#define SHARED_TEXT_GRID_H

#include "devices/graphics.h"
#include "utilities/font.h"

typedef struct {
    TextCell *cells;        /* the driver's */
    unsigned width, height; /* of the screen, in pixels */
    unsigned columns, rows; /* 0: the text mode isn't open */
    unsigned cursor_column, cursor_row;
    bool cursor_visible;
} TextGrid;

/* The ANSI colors, which a cell's ink and paper number. */
extern const Color text_colors[16];

/* How many cells a screen has: an empty border of one character stays around them. */
#define TEXT_CELLS(width, height) (((width) / FONT_WIDTH - 2) * ((height) / FONT_HEIGHT - 2))

/* An empty grid (spaces, ink 7, paper 0) with the cursor hidden. `cells` has at least
 * TEXT_CELLS(width, height). */
void text_grid_open(TextGrid *grid, TextCell *cells, unsigned width, unsigned height);

/* Whether text_grid_write would take the cells, for a driver that writes them in pieces. */
Error text_grid_check(const TextGrid *grid, unsigned column, unsigned row, const TextCell *cells,
                      unsigned count);

/* As the calls of graphics.h. A grid that isn't open (all zeros) refuses them. */
Error text_grid_write(TextGrid *grid, unsigned column, unsigned row, const TextCell *cells,
                      unsigned count);
Error text_grid_scroll(TextGrid *grid, unsigned rows);
Error text_grid_place_cursor(TextGrid *grid, unsigned column, unsigned row, bool visible);

/* Line `y` of the picture: `width` numbers of text_colors. */
void text_grid_line(const TextGrid *grid, unsigned y, bool cursor_lit, uint8_t *to);

#endif

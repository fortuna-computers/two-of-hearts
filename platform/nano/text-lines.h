/* The text mode's picture on the Nano: each line is made from the cells and the font when the
 * monitor needs it, so there is no framebuffer. It knows nothing of devices or of video.c.
 * Full description: doc/internals/nano.md "Graphics" */
#ifndef NANO_TEXT_LINES_H
#define NANO_TEXT_LINES_H

#include "text-grid.h"

/* Copies the font to the internal memory. Before anything else here. */
void text_lines_init(void);

/* The cell as the lines want it: its character is the place of the shape in the copy. Below 128 that
 * is the character itself, so the empty cells of text_grid_open are right as they are. */
TextCell text_lines_cell(TextCell cell);

/* The FONT_HEIGHT rows of a cell of text_lines_cell, with the leftmost pixel in bit 7. */
const uint8_t *text_lines_shape(TextCell cell);

/* Line y: `width` pixels, 0x0RGB, at a whole word. For the video's interrupt. The grid begins at an
 * even pixel: at 960x540 there are 8 on its left and 7 on its right. */
void text_lines_make(const TextGrid *grid, unsigned y, bool cursor_lit, uint16_t *out);

#endif

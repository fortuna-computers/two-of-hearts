/* Fortuna, 7x14: the font of kshell and of the text mode of graphics.
 * Full description: doc/internals/utilities.md */
#ifndef UTILITIES_FONT_H
#define UTILITIES_FONT_H

#include <stdint.h>

#define FONT_WIDTH 7
#define FONT_HEIGHT 14

/* The rows of a character, from the top, with the leftmost pixel in bit 7. That of "?" for one
 * that the font doesn't have. */
const uint8_t *font_shape(uint32_t character);

#endif

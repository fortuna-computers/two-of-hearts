/* The picture of the action "test_picture" of graphics, for the eye: whether it is complete, in its
 * place, round, steady and in the right colors. */
#ifndef TEST_PICTURE_H
#define TEST_PICTURE_H

#include <stdint.h>

#include "devices/graphics.h"

#define TEST_PICTURE_COLORS 65

void test_picture_palette(Color colors[TEST_PICTURE_COLORS]);

/* The numbers of one line of it, for a screen of this size. */
void test_picture_line(uint8_t *pixels, unsigned y, unsigned width, unsigned height);

#endif

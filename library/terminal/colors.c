/* 24-bit colors as the nearest of xterm's 256: 16 to 231 are a cube of 6 levels of each color, and 232 to 255 grays. The
 * first 16 aren't candidates, since each terminal shows its own. */
#include "inside.h"

static const uint8_t levels[6] = { 0, 95, 135, 175, 215, 255 };

static int nearest_level(int value)
{
    return value < 48 ? 0 : value < 115 ? 1 : (value - 35) / 40;
}

static int square(int value)
{
    return value * value;
}

uint8_t colors_nearest(uint8_t red, uint8_t green, uint8_t blue)
{
    int r = nearest_level(red), g = nearest_level(green), b = nearest_level(blue);
    int from_cube = square(levels[r] - red) + square(levels[g] - green) + square(levels[b] - blue);

    int average = (red + green + blue) / 3;
    int step = average < 8 ? 0 : average > 238 ? 23 : (average - 3) / 10;
    int gray = 8 + 10 * step;
    int from_gray = square(gray - red) + square(gray - green) + square(gray - blue);

    return (uint8_t)(from_gray < from_cube ? 232 + step : 16 + 36 * r + 6 * g + b);
}

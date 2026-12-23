#include "screens.h"

#define ALL_BITS 0xFF
#define DIGIT_W 3
#define DIGIT_H 5
#define DIGIT_SCALE 8

//                                R3 R2 R1 R0  G3 G2 G1 G0  B3 B2 B1 B0
const routing_t picture_routing = {7, 6, 5, 7,  4, 3, 2, 4,  1, 0, 1, 0};
#define OFF LINE_OFF
static const routing_t red_green_routing = {7, 6, 5, 4,  3, 2, 1, 0,  OFF, OFF, OFF, OFF};
static const routing_t blue_routing = {OFF, OFF, OFF, OFF,  OFF, OFF, OFF, OFF,  3, 2, 1, 0};

// Three bits per row, from the top.
static const uint8_t digits[10][DIGIT_H] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};

static void fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t value)
{
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++)
            fb[row * SCREEN_W + col] = value;
    }
}

static void draw_digit(uint8_t *fb, int x, int y, int digit)
{
    for (int row = 0; row < DIGIT_H; row++) {
        for (int col = 0; col < DIGIT_W; col++) {
            if (digits[digit][row] >> (DIGIT_W - 1 - col) & 1)
                fill_rect(fb, x + col * DIGIT_SCALE, y + row * DIGIT_SCALE,
                          DIGIT_SCALE, DIGIT_SCALE, ALL_BITS);
        }
    }
}

// Two digits, which is enough for every GPIO.
static void draw_number(uint8_t *fb, int x, int y, int number)
{
    if (number >= 10)
        draw_digit(fb, x, y, number / 10);
    draw_digit(fb, x + (DIGIT_W + 1) * DIGIT_SCALE, y, number % 10);
}

// One bar per line, each lighting only its own, with the GPIO's number above. The number
// uses every line of the screen, so it can be read when its own line is dead.
static void draw_line_bars(uint8_t *fb, int first_line, int count, const routing_t routing)
{
    const int pitch = SCREEN_W / count;
    for (int i = 0; i < count; i++) {
        int line = first_line + i;
        draw_number(fb, i * pitch + 20, 40, lines[line].gpio);
        fill_rect(fb, i * pitch + 5, 120, pitch - 10, 460, 1 << routing[line]);
    }
}

static void draw_red_green_lines(uint8_t *fb)
{
    draw_line_bars(fb, 0, 8, red_green_routing);
}

static void draw_blue_lines(uint8_t *fb)
{
    draw_line_bars(fb, 8, 4, blue_routing);
}

static void draw_steps(uint8_t *fb, int y, int h, const uint8_t *values, int count)
{
    const int left = 20, width = SCREEN_W - 2 * left;
    for (int i = 0; i < count; i++)
        fill_rect(fb, left + i * width / count, y, width / count, h, values[i]);
}

static void draw_picture(uint8_t *fb)
{
    const uint8_t white = 0xFF;
    fill_rect(fb, 0, 0, SCREEN_W, 1, white);
    fill_rect(fb, 0, SCREEN_H - 1, SCREEN_W, 1, white);
    fill_rect(fb, 0, 0, 1, SCREEN_H, white);
    fill_rect(fb, SCREEN_W - 1, 0, 1, SCREEN_H, white);

    // White, yellow, cyan, green, magenta, red, blue, black.
    const uint8_t bars[] = {0xFF, 0xFC, 0x1F, 0x1C, 0xE3, 0xE0, 0x03, 0x00};
    draw_steps(fb, 15, 115, bars, 8);

    uint8_t red[8], green[8], blue[4];
    for (int i = 0; i < 8; i++) {
        red[i] = i << 5;
        green[i] = i << 2;
    }
    for (int i = 0; i < 4; i++)
        blue[i] = i;
    draw_steps(fb, 145, 40, red, 8);
    draw_steps(fb, 190, 40, green, 8);
    draw_steps(fb, 235, 40, blue, 4);

    const int top = 292, cell = 18, size = 16 * cell;
    for (int i = 0; i < 256; i++)
        fill_rect(fb, 20 + i % 16 * cell, top + i / 16 * cell, cell, cell, i);

    // One pixel on, one off: blurs or shimmers if the monitor samples badly.
    for (int x = 330; x < 550; x += 2)
        fill_rect(fb, x, top, 1, size, white);
    for (int y = top; y < top + size; y += 2)
        fill_rect(fb, 560, y, 220, 1, white);
}

const screen_t screens[SCREEN_COUNT] = {
    {"red and green lines", red_green_routing, draw_red_green_lines},
    {"blue lines", blue_routing, draw_blue_lines},
    {"picture", picture_routing, draw_picture},
};

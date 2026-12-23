#include "screens.h"

#include <string.h>

#define MAX_LEVEL 15
#define LEVELS (MAX_LEVEL + 1)
#define CUBE_SIDE 6
#define CUBE_STEP 3 // between the levels of the cube: 0, 3, 6, 9, C, F

static uint16_t rgb(int r, int g, int b)
{
    return r << 8 | g << 4 | b;
}

static void fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t value)
{
    for (int row = y; row < y + h; row++)
        memset(&fb[row * SCREEN_W + x], value, w);
}

// The 6x6x6 cube, the grays it doesn't have, and black for the free entries.
void make_system_palette(uint16_t colors[PALETTE_SIZE])
{
    memset(colors, 0, PALETTE_SIZE * sizeof(colors[0]));
    int next = 0;
    for (int r = 0; r < CUBE_SIDE; r++) {
        for (int g = 0; g < CUBE_SIDE; g++) {
            for (int b = 0; b < CUBE_SIDE; b++)
                colors[next++] = rgb(r * CUBE_STEP, g * CUBE_STEP, b * CUBE_STEP);
        }
    }
    for (int level = 0; level < LEVELS; level++) {
        if (level % CUBE_STEP != 0)
            colors[next++] = rgb(level, level, level);
    }
}

static void draw_grid(uint8_t *fb)
{
    const int cells = 16;
    for (int i = 0; i < PALETTE_SIZE; i++) {
        int row = i / cells, col = i % cells;
        int top = row * SCREEN_H / cells, bottom = (row + 1) * SCREEN_H / cells;
        fill_rect(fb, col * SCREEN_W / cells, top, SCREEN_W / cells, bottom - top, i);
    }
}

// Red, green, blue and gray, LEVELS entries each; the last one is white.
#define RAMPS 4
#define WHITE_INDEX (RAMPS * LEVELS - 1)

static void make_ramp_palette(uint16_t colors[PALETTE_SIZE])
{
    memset(colors, 0, PALETTE_SIZE * sizeof(colors[0]));
    for (int level = 0; level < LEVELS; level++) {
        colors[level] = rgb(level, 0, 0);
        colors[LEVELS + level] = rgb(0, level, 0);
        colors[2 * LEVELS + level] = rgb(0, 0, level);
        colors[3 * LEVELS + level] = rgb(level, level, level);
    }
}

static void draw_ramps(uint8_t *fb)
{
    const int w = SCREEN_W / LEVELS, h = SCREEN_H / RAMPS;
    for (int i = 0; i < RAMPS * LEVELS; i++)
        fill_rect(fb, i % LEVELS * w, i / LEVELS * h, w, h, i);

    fill_rect(fb, 0, 0, SCREEN_W, 1, WHITE_INDEX);
    fill_rect(fb, 0, SCREEN_H - 1, SCREEN_W, 1, WHITE_INDEX);
    fill_rect(fb, 0, 0, 1, SCREEN_H, WHITE_INDEX);
    fill_rect(fb, SCREEN_W - 1, 0, 1, SCREEN_H, WHITE_INDEX);
}

// Once around the color wheel: in each sixth one color rises or falls, the others stay.
void make_hue_palette(uint16_t colors[PALETTE_SIZE])
{
    for (int i = 0; i < PALETTE_SIZE; i++) {
        int sixth = i * 6 / PALETTE_SIZE;
        int up = (i * 6 % PALETTE_SIZE) * LEVELS / PALETTE_SIZE;
        int down = MAX_LEVEL - up;
        const uint16_t wheel[6] = {
            rgb(MAX_LEVEL, up, 0), rgb(down, MAX_LEVEL, 0), rgb(0, MAX_LEVEL, up),
            rgb(0, down, MAX_LEVEL), rgb(up, 0, MAX_LEVEL), rgb(MAX_LEVEL, 0, down),
        };
        colors[i] = wheel[sixth];
    }
}

static void draw_diagonals(uint8_t *fb)
{
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++)
            fb[y * SCREEN_W + x] = (x + y) & 0xFF;
    }
}

const screen_t screens[SCREEN_COUNT] = {
    {"system palette", draw_grid, make_system_palette, false, NULL},
    {"ramps", draw_ramps, make_ramp_palette, false, NULL},
    {"animation", draw_diagonals, make_hue_palette, true, NULL},
    {"window", draw_grid, make_system_palette, false, make_hue_palette},
};

const screen_t *const ramps_screen = &screens[1];

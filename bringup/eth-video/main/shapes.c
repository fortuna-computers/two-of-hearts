#include "shapes.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "video.h"

#define FRAMEBUFFER_SIZE (SCREEN_W * SCREEN_H)
#define CACHE_LINE 64
#define GRID 60 // divides both sides of the screen

// In the system palette (screens.c), a cube of 6 levels of red, green and blue.
#define COLOR(r, g, b) ((r) * 36 + (g) * 6 + (b))
#define BLACK COLOR(0, 0, 0)
#define GRAY COLOR(2, 2, 2)
#define WHITE COLOR(5, 5, 5)

static uint8_t *fb;

static void draw_grid(void)
{
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++) {
            const bool edge = x == 0 || y == 0 || x == SCREEN_W - 1 || y == SCREEN_H - 1;
            const bool line = x % GRID == 0 || y % GRID == 0;
            fb[y * SCREEN_W + x] = edge ? WHITE : line ? GRAY : BLACK;
        }
    }
}

static void draw_block(int column, int row, uint8_t color)
{
    for (int y = row * GRID + 1; y < (row + 1) * GRID; y++)
        memset(&fb[y * SCREEN_W + column * GRID + 1], color, GRID - 1);
}

static void draw_diagonals(void)
{
    for (int x = 0; x < SCREEN_W; x++) {
        const int y = x * SCREEN_H / SCREEN_W;
        fb[y * SCREEN_W + x] = WHITE;
        fb[(SCREEN_H - 1 - y) * SCREEN_W + x] = WHITE;
    }
}

// About one pixel thick.
static void draw_circle(int radius)
{
    for (int y = -radius; y <= radius; y++) {
        for (int x = -radius; x <= radius; x++) {
            if (abs(x * x + y * y - radius * radius) < radius)
                fb[(SCREEN_H / 2 + y) * SCREEN_W + SCREEN_W / 2 + x] = WHITE;
        }
    }
}

bool shapes_show(void)
{
    if (fb == NULL)
        fb = heap_caps_aligned_alloc(CACHE_LINE, FRAMEBUFFER_SIZE, MALLOC_CAP_SPIRAM);
    if (fb == NULL) {
        printf("FAILED: no memory for the shapes\n");
        return false;
    }
    draw_grid();
    const uint8_t colors[] = {COLOR(5, 0, 0), COLOR(0, 5, 0), COLOR(0, 0, 5), COLOR(5, 5, 0)};
    for (int i = 0; i < sizeof(colors); i++) {
        draw_block(1, 1 + 2 * i, colors[i]);
        draw_block(14, 1 + 2 * i, colors[i]);
    }
    draw_diagonals();
    draw_circle(120);
    draw_circle(240);
    video_set_framebuffer(fb);
    return true;
}

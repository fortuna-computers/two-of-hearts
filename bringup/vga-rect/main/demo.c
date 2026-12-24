#include "demo.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "rect.h"

#define DEMO_WINDOW_W 480
#define DEMO_WINDOW_H 270
#define PIXELS_PER_FRAME 2
#define PIECE_W 256
#define PIECE_H 16
#define FRAMES_PER_S 60
#define MEASURE_FRAMES (5 * FRAMES_PER_S)

typedef struct {
    const char *name;
    rect_copy_t copy;
    int frames_per_step;
} demo_t;

static const demo_t demos[DEMO_SCREENS] = {
    {"DMA, 60 steps/s", rect_copy_dma, 1},
    {"DMA, 30 steps/s", rect_copy_dma, 2},
    {"CPU, 60 steps/s", rect_copy_cpu, 1},
    {"CPU, 30 steps/s", rect_copy_cpu, 2},
};

static picture_t desktop, window;

// Indexes of the system palette's 6x6x6 cube.
static uint8_t cube(int r, int g, int b)
{
    return (r * 6 + g) * 6 + b;
}

static void draw_rect(const picture_t *picture, rect_t r, uint8_t value)
{
    for (int y = r.y; y < r.y + r.h; y++)
        memset(&picture->pixels[y * picture->width + r.x], value, r.w);
}

// Blue and green squares with thin lines, where a piece left behind stands out.
static void draw_desktop(void)
{
    const int cell = 30;
    for (int y = 0; y < desktop.height; y++) {
        for (int x = 0; x < desktop.width; x++) {
            bool line = x % cell == 0 || y % cell == 0;
            bool odd = (x / cell + y / cell) % 2;
            desktop.pixels[y * desktop.width + x] =
                line ? cube(3, 4, 5) : odd ? cube(0, 1, 3) : cube(0, 2, 2);
        }
    }
}

// Vertical bars, where tearing shows as a step, under a red title bar.
static void draw_window(void)
{
    const int title_h = 20, bar = 16;
    draw_rect(&window, (rect_t){0, 0, window.width, window.height}, cube(5, 5, 5));
    for (int x = bar; x < window.width - bar; x += 2 * bar)
        draw_rect(&window, (rect_t){x, title_h, bar, window.height - title_h}, cube(1, 1, 1));
    draw_rect(&window, (rect_t){1, 1, window.width - 2, title_h - 1}, cube(4, 0, 0));
    draw_rect(&window, (rect_t){0, window.height - 1, window.width, 1}, cube(5, 0, 0));
}

bool demo_init(void)
{
    if (!(picture_alloc(&desktop, SCREEN_W, SCREEN_H) &&
          picture_alloc(&window, DEMO_WINDOW_W, DEMO_WINDOW_H)))
        return false;
    draw_desktop();
    draw_window();
    return true;
}

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

static bool copy_in_pieces(rect_copy_t copy, const picture_t *from, int from_x, int from_y,
                           const picture_t *to_picture, rect_t to)
{
    for (int y = 0; y < to.h; y += PIECE_H) {
        for (int x = 0; x < to.w; x += PIECE_W) {
            const rect_t piece = {to.x + x, to.y + y, smaller(PIECE_W, to.w - x),
                                  smaller(PIECE_H, to.h - y)};
            if (!copy(from, from_x + x, from_y + y, to_picture, piece))
                return false;
        }
    }
    return true;
}

static bool copy_desktop(rect_copy_t copy, const picture_t *framebuffer, rect_t to)
{
    return copy_in_pieces(copy, &desktop, to.x, to.y, framebuffer, to);
}

// With pauses: the whole screen at full speed would shift the picture for good.
static bool show_desktop(const picture_t *framebuffer)
{
    for (int y = 0; y < SCREEN_H; y += PIECE_H) {
        const rect_t band = {0, y, SCREEN_W, smaller(PIECE_H, SCREEN_H - y)};
        if (!copy_desktop(rect_copy_cpu, framebuffer, band))
            return false;
        vTaskDelay(1);
    }
    return true;
}

// First the strips that the window leaves, then the window in its new place.
static bool move_window(rect_copy_t copy, const picture_t *framebuffer, rect_t old, rect_t new)
{
    const int dx = new.x - old.x, dy = new.y - old.y;
    const rect_t side = {dx > 0 ? old.x : new.x + new.w, old.y, abs(dx), old.h};
    const rect_t end = {old.x, dy > 0 ? old.y : new.y + new.h, old.w, abs(dy)};
    return copy_desktop(copy, framebuffer, side) && copy_desktop(copy, framebuffer, end) &&
           copy_in_pieces(copy, &window, 0, 0, framebuffer, new);
}

// The next position on one axis; turns back at the edges.
static int bounce(int position, int *step, int max)
{
    if (position + *step < 0 || position + *step > max)
        *step = -*step;
    return position + *step;
}

bool demo_run(int screen, const picture_t *framebuffer, bool (*stop)(void))
{
    const demo_t *demo = &demos[screen];
    const int measured_steps = MEASURE_FRAMES / demo->frames_per_step;
    rect_t place = {0, 0, window.width, window.height};
    int dx = PIXELS_PER_FRAME * demo->frames_per_step, dy = dx;

    if (!show_desktop(framebuffer))
        return false;
    int64_t work = 0, longest = 0;
    video_begin_measure();
    for (int step = 1; !stop(); step++) {
        // Setting what is already set only waits for the next frame.
        for (int i = 0; i < demo->frames_per_step; i++)
            video_set_framebuffer(framebuffer->pixels);

        rect_t next = place;
        next.x = bounce(place.x, &dx, SCREEN_W - place.w);
        next.y = bounce(place.y, &dy, SCREEN_H - place.h);
        int64_t start = esp_timer_get_time();
        if (!move_window(demo->copy, framebuffer, place, next))
            return false;
        int64_t used = esp_timer_get_time() - start;
        place = next;

        if (step > measured_steps)
            continue;
        work += used;
        longest = used > longest ? used : longest;
        if (step == measured_steps) {
            video_stats_t stats = video_end_measure();
            printf("demo %d: %s, a step takes %.2f ms, at most %.2f: ", screen + 1, demo->name,
                   work / 1000.0 / measured_steps, longest / 1000.0);
            video_report(&stats);
        }
    }
    return true;
}

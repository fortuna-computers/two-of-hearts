#include "checks.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SIGNAL_US 100000

/* ---- The lines made from the characters ---- */

#define SMALL_COLUMNS 5
#define SMALL_ROWS 2
#define SMALL_HEIGHT ((SMALL_ROWS + 2) * FONT_HEIGHT + 3)
#define MAX_SMALL_WIDTH ((SMALL_COLUMNS + 3) * FONT_WIDTH)
#define GUARD 4       // pixels before and after the line, that must stay as they are; whole words
#define UNTOUCHED 0xBEEF

// One that the font doesn't have too: it must come out as "?".
static const uint32_t small_text[SMALL_ROWS][SMALL_COLUMNS] = {
    {'A', 'g', '@', 0x2588, 'M'},
    {0x4E00, 0xE7, '|', '_', 0x253C},
};

static int small_ink(int column, int row)
{
    return (row * SMALL_COLUMNS + column) * 3 % TEXT_COLORS;
}

static int small_paper(int column, int row)
{
    return (small_ink(column, row) + 7) % TEXT_COLORS;
}

// Worked out from the font and the coordinates alone, pixel by pixel.
static uint16_t expected_pixel(const text_t *text, int x, int y, bool cursor_lit)
{
    int left = (text->width - SMALL_COLUMNS * FONT_WIDTH) / 2;
    left += left % 2; // the grid starts at a whole word
    int grid_x = x - left;
    int grid_y = y - (text->height - SMALL_ROWS * FONT_HEIGHT) / 2;
    if (grid_x < 0 || grid_x >= SMALL_COLUMNS * FONT_WIDTH || grid_y < 0 ||
        grid_y >= SMALL_ROWS * FONT_HEIGHT)
        return 0;
    int column = grid_x / FONT_WIDTH, row = grid_y / FONT_HEIGHT;
    int ink = small_ink(column, row), paper = small_paper(column, row);
    if (cursor_lit && text->cursor_visible && column == text->cursor_column &&
        row == text->cursor_row) {
        ink = TEXT_CURSOR_INK;
        paper = TEXT_CURSOR_PAPER;
    }
    uint8_t bits = font_shape(small_text[row][column])[grid_y % FONT_HEIGHT];
    return text_colors[bits >> (7 - grid_x % FONT_WIDTH) & 1 ? ink : paper];
}

static bool check_picture(const text_t *text, bool cursor_lit)
{
    static _Alignas(uint32_t) uint16_t line[GUARD + MAX_SMALL_WIDTH + GUARD];
    for (int y = 0; y < text->height; y++) {
        for (int i = 0; i < GUARD + text->width + GUARD; i++)
            line[i] = UNTOUCHED;
        text_make_line(text, y, cursor_lit, line + GUARD);
        for (int x = -GUARD; x < text->width + GUARD; x++) {
            bool outside = x < 0 || x >= text->width;
            uint16_t want = outside ? UNTOUCHED : expected_pixel(text, x, y, cursor_lit);
            if (line[GUARD + x] != want) {
                printf("FAILED: text %d wide, cursor %s: pixel %d,%d is %03x, not %03x\n",
                       text->width, cursor_lit ? "lit" : "not lit", x, y, line[GUARD + x], want);
                return false;
            }
        }
    }
    return true;
}

bool check_lines(const text_memory_t *memory)
{
    // Every number of pixels that can be left over for the border.
    const int first_width = (SMALL_COLUMNS + 2) * FONT_WIDTH;
    for (int width = first_width; width < first_width + FONT_WIDTH; width++) {
        text_t text;
        text_open(&text, memory, width, SMALL_HEIGHT);
        if (text.columns != SMALL_COLUMNS || text.rows != SMALL_ROWS) {
            printf("FAILED: a grid of %dx%d at %d pixels\n", text.columns, text.rows, width);
            return false;
        }
        for (int row = 0; row < SMALL_ROWS; row++) {
            for (int column = 0; column < SMALL_COLUMNS; column++)
                text_put(&text, column, row, small_text[row][column], small_ink(column, row),
                         small_paper(column, row));
        }
        // Hidden, then in every cell.
        if (!check_picture(&text, true))
            return false;
        text.cursor_visible = true;
        for (int i = 0; i < SMALL_COLUMNS * SMALL_ROWS; i++) {
            text.cursor_column = i % SMALL_COLUMNS;
            text.cursor_row = i / SMALL_COLUMNS;
            if (!check_picture(&text, true) || !check_picture(&text, false))
                return false;
        }
    }
    printf("lines: every pixel as in the font, at %d widths\n", FONT_WIDTH);
    return true;
}

/* ---- The signal at the pins ---- */

// With the whole screen in one color, of one line only: that line's pin must be high for the
// visible part of the frame, the others never, and none during the sync pulses.
// HSYNC lasts only 0.6 us at 960x540, about two register reads, so the sync lines are read just
// before the colors: these may come after the pulse, but still in the 2 us of back porch, where
// they must be low too. An interrupt in between would break that.
static bool check_line(const signal_t *signal, int lit)
{
    const double want_high = 100.0 * signal->timing.h_res * signal->timing.v_res /
                             (signal_line_total(signal) * signal_frame_total(signal));
    const uint64_t syncs[] = {1ULL << HSYNC_GPIO, 1ULL << VSYNC_GPIO};

    uint32_t samples = 0, sync_samples[2] = {0}, high_in_sync = 0;
    uint32_t high[COLOR_LINES] = {0};
    int64_t start = esp_timer_get_time();
    while (esp_timer_get_time() - start < SIGNAL_US) {
        portDISABLE_INTERRUPTS();
        uint64_t before = read_pins(), pins = read_pins();
        portENABLE_INTERRUPTS();
        bool in_sync = false;
        for (int s = 0; s < 2; s++) {
            bool active = before & syncs[s];
            sync_samples[s] += active;
            in_sync = in_sync || active;
        }
        samples++;
        for (int i = 0; i < COLOR_LINES; i++) {
            bool level = pins >> lines[i].gpio & 1;
            high[i] += level;
            high_in_sync += level && in_sync;
        }
    }

    double share = 100.0 * high[lit] / samples;
    bool ok = fabs(share - want_high) <= 2 && high_in_sync == 0 && sync_samples[0] > 0 &&
              sync_samples[1] > 0;
    for (int i = 0; i < COLOR_LINES; i++)
        ok = ok && (i == lit || high[i] == 0);

    printf("%s%s alone: high %.1f%% of %lu samples (%.1f%% wanted)", ok ? "" : "FAILED: ",
           lines[lit].name, share, (unsigned long)samples, want_high);
    if (!ok) {
        printf("; %lu samples in HSYNC, %lu in VSYNC, %lu times high there; other lines high:",
               (unsigned long)sync_samples[0], (unsigned long)sync_samples[1],
               (unsigned long)high_in_sync);
        for (int i = 0; i < COLOR_LINES; i++) {
            if (i != lit && high[i] > 0)
                printf(" %s", lines[i].name);
        }
    }
    printf("\n");
    return ok;
}

bool check_signal(const signal_t *signal, const routing_t routing)
{
    static uint16_t colors[PALETTE_SIZE];
    bool ok = true;
    for (int i = 0; i < COLOR_LINES; i++) {
        colors[0] = 1 << routing[i]; // the framebuffer is all 0
        video_set_palette(colors);
        video_wait_frames(2);
        ok = check_line(signal, i) && ok;
    }
    return ok;
}

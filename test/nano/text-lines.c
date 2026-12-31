/* The lines of the text mode (platform/nano/text-lines.h) against those of text-grid.h, which the
 * emulator shows. No video is needed. */
#include "text-lines.h"

#include <string.h>

#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "test.h"
#include "utilities/font.h"

#define MOST_WIDTH 96
#define HEIGHT (5 * FONT_HEIGHT + 3) /* three rows */
#define MOST_CELLS TEXT_CELLS(MOST_WIDTH, HEIGHT)
#define GUARD 0xbeef

static const unsigned widths[] = {
    77, /* 9 columns, 7 pixels on each side before the shift */
    70, /* 8 columns */
    83, /* 9 columns and 6 pixels left over */
    76, /* 8, the same */
};
#define WIDTHS (sizeof widths / sizeof widths[0])

static TextCell wanted_cells[MOST_CELLS], cells[MOST_CELLS];
static TextGrid wanted, grid; /* the same text */

static void open_grids(unsigned width)
{
    text_grid_open(&wanted, wanted_cells, width, HEIGHT);
    text_grid_open(&grid, cells, width, HEIGHT);
}

static void put(unsigned at, TextCell cell)
{
    TextCell changed = text_lines_cell(cell);
    unsigned column = at % grid.columns, row = at / grid.columns;

    CHECK(text_grid_write(&wanted, column, row, &cell, 1) == OK);
    CHECK(text_grid_write(&grid, column, row, &changed, 1) == OK);
}

static void place_cursor(unsigned column, unsigned row, bool visible)
{
    CHECK(text_grid_place_cursor(&wanted, column, row, visible) == OK);
    CHECK(text_grid_place_cursor(&grid, column, row, visible) == OK);
}

static uint16_t color_of(uint8_t number)
{
    const Color *c = &text_colors[number];

    return (uint16_t)(c->red / 17 << 8 | c->green / 17 << 4 | c->blue / 17);
}

/* How many pixels and guards of the whole picture are wrong. */
static unsigned wrong_pixels(bool cursor_lit)
{
    static _Alignas(4) uint16_t out[2 + MOST_WIDTH + 2];
    static uint8_t numbers[MOST_WIDTH];
    unsigned shift = (grid.width - grid.columns * FONT_WIDTH) / 2 % 2; /* to an even pixel */
    unsigned wrong = 0;

    for (unsigned y = 0; y < HEIGHT; y++) {
        for (unsigned i = 0; i < sizeof out / sizeof out[0]; i++)
            out[i] = GUARD;
        text_grid_line(&wanted, y, cursor_lit, numbers);
        text_lines_make(&grid, y, cursor_lit, out + 2);

        wrong += out[0] != GUARD || out[1] != GUARD || out[2 + grid.width] != GUARD ||
                 out[3 + grid.width] != GUARD;
        for (unsigned x = 0; x < grid.width; x++)
            wrong += out[2 + x] != color_of(x < shift ? 0 : numbers[x - shift]);
    }
    return wrong;
}

static void test_characters(void)
{
    static const uint16_t missing[] = { 1, 31, 127, 128, 0x4e00, 0xffff };
    const uint8_t *unknown = font_shape('?');
    unsigned at = 0, count = 0;

    for (uint32_t c = 0; c < 0x10000; c++) {
        if (font_shape(c) == unknown && c != '?')
            continue;
        put(at++, (TextCell){ (uint16_t)c, 14, 1 });
        count++;
        if (at == grid.columns * grid.rows) {
            CHECK(wrong_pixels(false) == 0);
            at = 0;
        }
    }
    CHECK(wrong_pixels(false) == 0);
    CHECK(count == 384);

    for (unsigned i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        CHECK(font_shape(missing[i]) == unknown);
        put(i, (TextCell){ missing[i], 2, 5 });
    }
    CHECK(wrong_pixels(false) == 0);
}

static void test_colors(void)
{
    unsigned at = 0;

    for (unsigned both = 0; both < 256; both++) {
        put(at++, (TextCell){ 'R', (uint8_t)(both / 16), (uint8_t)(both % 16) });
        if (at == grid.columns * grid.rows || both == 255) {
            CHECK(wrong_pixels(false) == 0);
            at = 0;
        }
    }
}

static void test_cursor(void)
{
    const unsigned last_column = grid.columns - 1, last_row = grid.rows - 1;

    for (unsigned i = 0; i < grid.columns * grid.rows; i++)
        put(i, (TextCell){ (uint16_t)('a' + i % 26), 3, 4 });
    for (unsigned corner = 0; corner < 4; corner++) {
        place_cursor(corner % 2 * last_column, corner / 2 * last_row, true);
        CHECK(wrong_pixels(true) == 0);
        CHECK(wrong_pixels(false) == 0);
    }
    place_cursor(last_column, last_row, false);
    CHECK(wrong_pixels(true) == 0);
}

void kernel_main(void)
{
    uint64_t start_us = time_now_us();

    text_lines_init();
    log_info("test", "the copy of the font took %u us", (unsigned)(time_now_us() - start_us));
    for (unsigned i = 0; i < WIDTHS; i++) {
        open_grids(widths[i]);
        CHECK(grid.columns == widths[i] / FONT_WIDTH - 2 && grid.rows == 3);
        CHECK(wrong_pixels(true) == 0); /* nothing but spaces */
        test_characters();
        test_colors();
        test_cursor();
    }
    test_end();
}

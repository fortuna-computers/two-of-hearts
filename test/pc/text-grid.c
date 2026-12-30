/* The grid of the text mode (platform/shared/text-grid.h), without a driver. */
#include "text-grid.h"

#include <string.h>

#include "kernel.h"
#include "test.h"

#define BIGGEST_WIDTH 960

static TextCell cells[TEXT_CELLS(960, 540)];
static TextGrid grid;

static const struct {
    unsigned width, height, columns, rows;
} sizes[] = {
    { 960, 540, 135, 36 },
    { 800, 600, 112, 40 },
    { 848, 480, 119, 32 },
    { 640, 480, 89, 32 },
};
#define SIZES (sizeof sizes / sizeof sizes[0])

static void open_960(void)
{
    text_grid_open(&grid, cells, 960, 540);
}

static void test_sizes(void)
{
    for (unsigned i = 0; i < SIZES; i++) {
        memset(cells, 0xff, sizeof cells);
        text_grid_open(&grid, cells, sizes[i].width, sizes[i].height);
        CHECK(grid.columns == sizes[i].columns && grid.rows == sizes[i].rows);
        CHECK(TEXT_CELLS(sizes[i].width, sizes[i].height) == sizes[i].columns * sizes[i].rows);
        CHECK(!grid.cursor_visible);

        size_t wrong = 0;
        for (size_t c = 0; c < (size_t)grid.columns * grid.rows; c++)
            wrong += cells[c].character != ' ' || cells[c].ink != 7 || cells[c].paper != 0;
        CHECK(wrong == 0);
    }
}

/* The colors of the picture's pixels in the cell at (column, row), against a shape. */
static size_t wrong_in_cell(unsigned column, unsigned row, uint32_t character, uint8_t ink,
                            uint8_t paper, bool cursor_lit)
{
    const uint8_t *shape = font_shape(character);
    unsigned left = (grid.width - grid.columns * FONT_WIDTH) / 2;
    unsigned top = (grid.height - grid.rows * FONT_HEIGHT) / 2;
    uint8_t line[BIGGEST_WIDTH];
    size_t wrong = 0;

    for (unsigned y = 0; y < FONT_HEIGHT; y++) {
        text_grid_line(&grid, top + row * FONT_HEIGHT + y, cursor_lit, line);
        for (unsigned x = 0; x < FONT_WIDTH; x++)
            wrong += line[left + column * FONT_WIDTH + x] !=
                     (shape[y] & (0x80 >> x) ? ink : paper);
    }
    return wrong;
}

/* The pixels outside the cells that aren't color 0. */
static size_t wrong_in_border(void)
{
    unsigned left = (grid.width - grid.columns * FONT_WIDTH) / 2;
    unsigned top = (grid.height - grid.rows * FONT_HEIGHT) / 2;
    uint8_t line[BIGGEST_WIDTH];
    size_t wrong = 0;

    for (unsigned y = 0; y < grid.height; y++) {
        text_grid_line(&grid, y, true, line);
        for (unsigned x = 0; x < grid.width; x++) {
            bool inside = x >= left && x < left + grid.columns * FONT_WIDTH && y >= top &&
                          y < top + grid.rows * FONT_HEIGHT;
            wrong += !inside && line[x] != 0;
        }
    }
    return wrong;
}

static void test_picture(void)
{
    static const TextCell letter = { 'A', 1, 12 };

    for (unsigned i = 0; i < SIZES; i++) {
        text_grid_open(&grid, cells, sizes[i].width, sizes[i].height);
        unsigned last_column = grid.columns - 1, last_row = grid.rows - 1;

        CHECK(text_grid_write(&grid, 0, 0, &letter, 1) == OK);
        CHECK(text_grid_write(&grid, last_column, last_row, &letter, 1) == OK);
        CHECK(wrong_in_cell(0, 0, 'A', 1, 12, false) == 0);
        CHECK(wrong_in_cell(last_column, last_row, 'A', 1, 12, false) == 0);
        CHECK(wrong_in_cell(1, 0, ' ', 7, 0, false) == 0);

        /* With color in every cell, what is left of 0 is the border. */
        for (unsigned row = 0; row < grid.rows; row++)
            for (unsigned column = 0; column < grid.columns; column++)
                CHECK(text_grid_write(&grid, column, row, &(TextCell){ ' ', 15, 15 }, 1) == OK);
        CHECK(wrong_in_border() == 0);
    }
}

static void test_characters(void)
{
    static const TextCell pair[2] = { { 0x4e00, 15, 4 }, { 0, 15, 4 } };
    static const uint8_t nothing[FONT_HEIGHT];

    open_960();
    CHECK(text_grid_write(&grid, 0, 0, pair, 2) == OK);
    CHECK(wrong_in_cell(0, 0, '?', 15, 4, false) == 0);
    CHECK(memcmp(font_shape(0), nothing, sizeof nothing) == 0);
    CHECK(wrong_in_cell(1, 0, 0, 15, 4, false) == 0);
}

static void test_write(void)
{
    static const TextCell three[3] = { { 'a', 2, 0 }, { 'b', 3, 0 }, { 'c', 4, 0 } };
    static const TextCell bad_ink[3] = { { 'x', 1, 1 }, { 'x', 1, 1 }, { 'x', 16, 1 } };
    static const TextCell bad_paper = { 'x', 1, 16 };
    static TextCell before[TEXT_CELLS(960, 540)];

    open_960();
    CHECK(text_grid_write(&grid, 132, 35, three, 3) == OK);
    CHECK(cells[36 * 135 - 1].character == 'c' && cells[36 * 135 - 3].character == 'a');
    memcpy(before, cells, sizeof cells);
    CHECK(text_grid_write(&grid, 133, 35, three, 3) == ERROR_BAD_REQUEST);
    CHECK(text_grid_write(&grid, 133, 0, three, 3) == ERROR_BAD_REQUEST); /* no next row */
    CHECK(text_grid_write(&grid, 136, 0, three, 0) == ERROR_BAD_REQUEST);
    CHECK(text_grid_write(&grid, 0, 36, three, 1) == ERROR_BAD_REQUEST);
    CHECK(text_grid_write(&grid, 1, 0, three, ~0u) == ERROR_BAD_REQUEST);
    CHECK(text_grid_write(&grid, 0, 0, bad_ink, 3) == ERROR_BAD_REQUEST);
    CHECK(text_grid_write(&grid, 0, 0, &bad_paper, 1) == ERROR_BAD_REQUEST);
    CHECK(text_grid_write(&grid, 0, 0, NULL, 0) == OK);
    CHECK(memcmp(before, cells, sizeof cells) == 0);

    TextGrid closed = { 0 };
    CHECK(text_grid_write(&closed, 0, 0, three, 0) == ERROR_BAD_REQUEST);
    CHECK(text_grid_scroll(&closed, 0) == ERROR_BAD_REQUEST);
    CHECK(text_grid_place_cursor(&closed, 0, 0, false) == ERROR_BAD_REQUEST);
}

/* A letter in each row, then a scroll. */
static void check_scroll(unsigned by)
{
    open_960();
    for (unsigned row = 0; row < grid.rows; row++)
        CHECK(text_grid_write(&grid, row, row, &(TextCell){ (uint16_t)('0' + row), 1, 2 }, 1) == OK);
    CHECK(text_grid_place_cursor(&grid, 3, 4, true) == OK);
    CHECK(text_grid_scroll(&grid, by) == OK);

    size_t wrong = 0;
    for (unsigned row = 0; row < grid.rows; row++)
        for (unsigned column = 0; column < grid.columns; column++) {
            const TextCell *c = &cells[row * grid.columns + column];
            bool had = by < grid.rows - row && column == row + by;
            wrong += c->character != (had ? '0' + row + by : ' ') || c->ink != (had ? 1 : 7) ||
                     c->paper != (had ? 2 : 0);
        }
    CHECK(wrong == 0);
    CHECK(grid.cursor_column == 3 && grid.cursor_row == 4 && grid.cursor_visible);
}

static void test_scroll(void)
{
    check_scroll(0);
    check_scroll(1);
    check_scroll(35);
    check_scroll(36);
    check_scroll(~0u);
}

static void test_cursor(void)
{
    static const TextCell letter = { 'g', 1, 4 };

    open_960();
    CHECK(text_grid_write(&grid, 2, 1, &letter, 1) == OK);
    CHECK(text_grid_place_cursor(&grid, 2, 1, true) == OK);
    CHECK(wrong_in_cell(2, 1, 'g', 0, 10, true) == 0);
    CHECK(wrong_in_cell(2, 1, 'g', 1, 4, false) == 0);
    CHECK(wrong_in_cell(3, 1, ' ', 7, 0, true) == 0);

    CHECK(text_grid_place_cursor(&grid, 2, 1, false) == OK);
    CHECK(wrong_in_cell(2, 1, 'g', 1, 4, true) == 0);

    CHECK(text_grid_place_cursor(&grid, 134, 35, true) == OK);
    CHECK(wrong_in_cell(134, 35, ' ', 0, 10, true) == 0);

    CHECK(text_grid_place_cursor(&grid, 135, 0, true) == ERROR_BAD_REQUEST);
    CHECK(text_grid_place_cursor(&grid, 0, 36, false) == ERROR_BAD_REQUEST);
    CHECK(grid.cursor_column == 134 && grid.cursor_row == 35);
}

void kernel_main(void)
{
    test_sizes();
    test_picture();
    test_characters();
    test_write();
    test_scroll();
    test_cursor();
    test_end();
}

#include "text-grid.h"

#include <string.h>

#define BORDER_COLOR 0
#define NORMAL_INK 7
#define CURSOR_PAPER 10 /* green */
#define CURSOR_INK 0

const Color text_colors[16] = {
    { 0x00, 0x00, 0x00 }, { 0xaa, 0x00, 0x00 }, { 0x00, 0xaa, 0x00 }, { 0xaa, 0x55, 0x00 },
    { 0x00, 0x00, 0xaa }, { 0xaa, 0x00, 0xaa }, { 0x00, 0xaa, 0xaa }, { 0xaa, 0xaa, 0xaa },
    { 0x55, 0x55, 0x55 }, { 0xff, 0x55, 0x55 }, { 0x55, 0xff, 0x55 }, { 0xff, 0xff, 0x55 },
    { 0x55, 0x55, 0xff }, { 0xff, 0x55, 0xff }, { 0x55, 0xff, 0xff }, { 0xff, 0xff, 0xff },
};

static const TextCell empty_cell = { ' ', NORMAL_INK, 0 };

static void empty(TextCell *cells, size_t count)
{
    for (size_t i = 0; i < count; i++)
        cells[i] = empty_cell;
}

void text_grid_open(TextGrid *grid, TextCell *cells, unsigned width, unsigned height)
{
    *grid = (TextGrid){
        .cells = cells,
        .width = width,
        .height = height,
        .columns = width / FONT_WIDTH - 2,
        .rows = height / FONT_HEIGHT - 2,
    };
    empty(cells, (size_t)grid->columns * grid->rows);
}

Error text_grid_check(const TextGrid *grid, unsigned column, unsigned row, const TextCell *cells,
                      unsigned count)
{
    if (row >= grid->rows || column > grid->columns || count > grid->columns - column)
        return ERROR_BAD_REQUEST;
    for (unsigned i = 0; i < count; i++)
        if (cells[i].ink > 15 || cells[i].paper > 15)
            return ERROR_BAD_REQUEST;
    return OK;
}

Error text_grid_write(TextGrid *grid, unsigned column, unsigned row, const TextCell *cells,
                      unsigned count)
{
    Error e = text_grid_check(grid, column, row, cells, count);

    if (e == OK && count > 0)
        memcpy(&grid->cells[(size_t)row * grid->columns + column], cells, count * sizeof *cells);
    return e;
}

Error text_grid_scroll(TextGrid *grid, unsigned rows)
{
    if (grid->rows == 0)
        return ERROR_BAD_REQUEST;
    if (rows > grid->rows)
        rows = grid->rows;

    size_t kept = (size_t)(grid->rows - rows) * grid->columns;
    size_t gone = (size_t)rows * grid->columns;

    memmove(grid->cells, grid->cells + gone, kept * sizeof *grid->cells);
    empty(grid->cells + kept, gone);
    return OK;
}

Error text_grid_place_cursor(TextGrid *grid, unsigned column, unsigned row, bool visible)
{
    if (column >= grid->columns || row >= grid->rows)
        return ERROR_BAD_REQUEST;
    grid->cursor_column = column;
    grid->cursor_row = row;
    grid->cursor_visible = visible;
    return OK;
}

/* Not checked by ThreadSanitizer: as a monitor, it reads while kshell writes, after a crash. */
__attribute__((no_sanitize_thread))
void text_grid_line(const TextGrid *grid, unsigned y, bool cursor_lit, uint8_t *to)
{
    /* What is left over after the cells is split between the two sides. */
    unsigned left = (grid->width - grid->columns * FONT_WIDTH) / 2;
    unsigned top = (grid->height - grid->rows * FONT_HEIGHT) / 2;

    memset(to, BORDER_COLOR, grid->width);
    if (y < top || y >= top + grid->rows * FONT_HEIGHT)
        return;

    unsigned row = (y - top) / FONT_HEIGHT, line = (y - top) % FONT_HEIGHT;

    to += left;
    for (unsigned column = 0; column < grid->columns; column++) {
        TextCell cell = grid->cells[(size_t)row * grid->columns + column];
        uint8_t bits = font_shape(cell.character)[line];

        if (cursor_lit && grid->cursor_visible && row == grid->cursor_row &&
            column == grid->cursor_column) {
            cell.ink = CURSOR_INK;
            cell.paper = CURSOR_PAPER;
        }
        for (unsigned x = 0; x < FONT_WIDTH; x++)
            *to++ = bits & (0x80 >> x) ? cell.ink : cell.paper;
    }
}

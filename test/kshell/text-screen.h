/* A screen for kshell's display: a GraphicsDriver with only the crash calls of the text mode, over
 * a grid of cells of the test's own. The test defines TEXT_SCREEN_COLUMNS and TEXT_SCREEN_ROWS,
 * the most that a screen has. */
#ifndef TEST_TEXT_SCREEN_H
#define TEST_TEXT_SCREEN_H

#include <string.h>

#include "devices/graphics.h"

typedef struct {
    unsigned columns, rows; /* set by the test before the display opens */
    unsigned cursor_column, cursor_row;
    bool cursor_visible;
    TextCell cells[TEXT_SCREEN_ROWS][TEXT_SCREEN_COLUMNS];
} TextScreen;

static TextScreen *text_screen; /* what the calls write on */
static int text_screen_refused; /* calls */

static void text_screen_empty_row(unsigned row)
{
    for (unsigned column = 0; column < TEXT_SCREEN_COLUMNS; column++)
        text_screen->cells[row][column] = (TextCell){ ' ', 7, 0 };
}

static Error text_screen_refuse(void)
{
    text_screen_refused++;
    return ERROR_BAD_REQUEST;
}

static Error text_screen_open(unsigned *columns, unsigned *rows)
{
    for (unsigned row = 0; row < TEXT_SCREEN_ROWS; row++)
        text_screen_empty_row(row);
    text_screen->cursor_column = text_screen->cursor_row = 0;
    text_screen->cursor_visible = false;
    *columns = text_screen->columns;
    *rows = text_screen->rows;
    return OK;
}

static Error text_screen_write(unsigned column, unsigned row, const TextCell *cells,
                               unsigned count)
{
    if (row >= text_screen->rows || column > text_screen->columns ||
        count > text_screen->columns - column)
        return text_screen_refuse();
    for (unsigned i = 0; i < count; i++) {
        if (cells[i].ink > 15 || cells[i].paper > 15)
            return text_screen_refuse();
        text_screen->cells[row][column + i] = cells[i];
    }
    return OK;
}

static Error text_screen_scroll(unsigned rows)
{
    for (unsigned row = 0; row < text_screen->rows; row++)
        if (row + rows < text_screen->rows)
            memcpy(text_screen->cells[row], text_screen->cells[row + rows],
                   sizeof text_screen->cells[row]);
        else
            text_screen_empty_row(row);
    return OK;
}

static Error text_screen_place_cursor(unsigned column, unsigned row, bool visible)
{
    if (column >= text_screen->columns || row >= text_screen->rows)
        return text_screen_refuse();
    text_screen->cursor_column = column;
    text_screen->cursor_row = row;
    text_screen->cursor_visible = visible;
    return OK;
}

static const GraphicsDriver text_screen_driver = {
    .crash_open_text = text_screen_open,
    .crash_write_text = text_screen_write,
    .crash_scroll_text = text_screen_scroll,
    .crash_place_cursor = text_screen_place_cursor,
};

#endif

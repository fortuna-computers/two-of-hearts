/* A line on the screen, through /dev/screen: doc/internals/screen.md. It is opened for each line, since between them it
 * is the terminal's. See message.h. */
#include "message.h"

#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "utilities/utf8.h"

#define SETTINGS "/dev/screen/settings"
#define TEXT "/dev/screen/text"
#define OTHER_CHARACTER '?' /* for what a cell of 16 bits can't have */

static const TextCell blank = { .character = ' ', .ink = 7, .paper = 0 };

typedef struct {
    TextCell *cells;
    int columns, rows;
    int column, row; /* of the cursor */
} Grid;

/* ---- In the grid's memory ---- */

static void clear_row(Grid *grid, int row)
{
    for (int column = 0; column < grid->columns; column++)
        grid->cells[row * grid->columns + column] = blank;
}

/* The cursor goes to the start of the next row, which is emptied. In the last one, all go up. */
static void begin_row(Grid *grid)
{
    if (grid->row < grid->rows - 1)
        grid->row++;
    else
        memmove(grid->cells, grid->cells + grid->columns,
                (size_t)(grid->rows - 1) * (size_t)grid->columns * sizeof *grid->cells);
    grid->column = 0;
    clear_row(grid, grid->row);
}

static void put_text(Grid *grid, const char *text)
{
    size_t left = strlen(text);

    begin_row(grid);
    while (left > 0) {
        uint32_t character;
        size_t size = utf8_decode(text, left, &character);

        if (grid->column == grid->columns)
            begin_row(grid);
        grid->cells[grid->row * grid->columns + grid->column] = (TextCell){
            .character = character <= 0xFFFF ? (uint16_t)character : OTHER_CHARACTER,
            .ink = blank.ink,
            .paper = blank.paper,
        };
        grid->column++;
        text += size;
        left -= size;
    }
}

/* ---- The screen ---- */

static Error read_place(Database *settings, Grid *grid)
{
    int64_t columns, rows, row;
    Error e = res2h_db_get_int(settings, "text_columns", &columns);

    if (e == OK)
        e = res2h_db_get_int(settings, "text_rows", &rows);
    if (e == OK)
        e = res2h_db_get_int(settings, "text_cursor_row", &row);
    if (e == OK)
        *grid = (Grid){ .columns = (int)columns, .rows = (int)rows, .row = (int)row };
    return e;
}

static Error save_place(Database *settings, const Grid *grid)
{
    Error e = res2h_db_set_int(settings, "text_cursor_column", grid->column);

    if (e == OK)
        e = res2h_db_set_int(settings, "text_cursor_row", grid->row);
    if (e == OK)
        e = res2h_db_set_bool(settings, "text_cursor_visible", true);
    if (e == OK)
        e = res2h_db_set_bool(settings, "text_mode", true);
    return e;
}

static Error write_grid(Grid *grid, const char *text)
{
    Block *block;
    void *memory;
    uint64_t size;
    Error e = res2h_block_open(TEXT, OPEN_WRITE, &block);

    if (e != OK)
        return e;
    e = res2h_block_size(block, &size);
    /* The screen got another size in the middle of this. */
    if (e == OK && size != (uint64_t)grid->columns * (uint64_t)grid->rows * sizeof(TextCell))
        e = ERROR_GONE;
    if (e == OK)
        e = res2h_block_map(block, &memory);
    if (e == OK) {
        grid->cells = memory;
        put_text(grid, text);
        e = res2h_flush(HANDLE(block), NULL);
    }
    res2h_block_close(block);
    return e;
}

static void log_fault(Error e)
{
    char line[100];

    snprintf(line, sizeof line, "the screen: %s", res2h_error_text(e));
    b2h_log(line);
}

void message_write(const char *text)
{
    Database *settings;
    Grid grid = { 0 };

    b2h_log(text);

    Error e = res2h_db_open(SETTINGS, OPEN_WRITE, &settings, NULL, 0);

    if (e == OK) {
        e = read_place(settings, &grid);
        if (e == OK && grid.columns > 0 && grid.rows > 0) { /* else there is no screen */
            e = write_grid(&grid, text);
            if (e == OK)
                e = save_place(settings, &grid);
        }

        Error closed = res2h_db_close(settings);

        if (e == OK)
            e = closed;
    }
    if (e != OK)
        log_fault(e);
}

void message_hide(void)
{
    Database *settings;
    Error e = res2h_db_open(SETTINGS, OPEN_WRITE, &settings, NULL, 0);

    if (e == OK) {
        e = res2h_db_set_bool(settings, "text_mode", false);

        Error closed = res2h_db_close(settings);

        if (e == OK)
            e = closed;
    }
    if (e != OK)
        log_fault(e);
}

/* The grid, the cursor and the size. See screen.h. */
#include "screen.h"

#include <stdio.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define SETTINGS "/dev/screen/settings"
#define TEXT "/dev/screen/text"
#define OTHER_CHARACTER '?' /* for what a cell of 16 bits can't have */

enum { COLUMNS_WITHOUT = 80, ROWS_WITHOUT = 24 }; /* while there is no screen */
enum { COLORS = 256, SCREEN_COLORS = 16 };

int screen_columns, screen_rows;

static Database *settings;
static Stream *changes;
static Block *text;     /* NULL: no screen */
static TextCell *cells; /* its memory */
static bool draw_all;
static TerminalCursor shown; /* the cursor, as it was last set */
static uint8_t screen_color[COLORS];

/* ---- Colors ---- */

typedef struct {
    int red, green, blue;
} Rgb;

/* Those of the text mode: doc/internals/drivers.md, "The text mode". */
static const Rgb of_screen[SCREEN_COLORS] = {
    { 0x00, 0x00, 0x00 }, { 0xaa, 0x00, 0x00 }, { 0x00, 0xaa, 0x00 }, { 0xaa, 0x55, 0x00 },
    { 0x00, 0x00, 0xaa }, { 0xaa, 0x00, 0xaa }, { 0x00, 0xaa, 0xaa }, { 0xaa, 0xaa, 0xaa },
    { 0x55, 0x55, 0x55 }, { 0xff, 0x55, 0x55 }, { 0x55, 0xff, 0x55 }, { 0xff, 0xff, 0x55 },
    { 0x55, 0x55, 0xff }, { 0xff, 0x55, 0xff }, { 0x55, 0xff, 0xff }, { 0xff, 0xff, 0xff },
};

/* Of xterm's 256, from 16 on: a cube of 6 levels of each, and then 24 grays. */
static Rgb of_xterm(int color)
{
    static const int levels[] = { 0, 95, 135, 175, 215, 255 };
    int gray = 8 + 10 * (color - 232), place = color - 16;

    if (color >= 232)
        return (Rgb){ gray, gray, gray };
    return (Rgb){ levels[place / 36], levels[place / 6 % 6], levels[place % 6] };
}

static int distance(Rgb a, Rgb b)
{
    int red = a.red - b.red, green = a.green - b.green, blue = a.blue - b.blue;

    return red * red + green * green + blue * blue;
}

static void make_colors(void)
{
    for (int color = 0; color < SCREEN_COLORS; color++)
        screen_color[color] = (uint8_t)color;
    for (int color = SCREEN_COLORS; color < COLORS; color++) {
        int nearest = 0;

        for (int i = 1; i < SCREEN_COLORS; i++)
            if (distance(of_screen[i], of_xterm(color)) < distance(of_screen[nearest], of_xterm(color)))
                nearest = i;
        screen_color[color] = (uint8_t)nearest;
    }
}

/* ---- Opening ---- */

/* Once: a screen that fails would do it at each drawing. */
static void log_fault(const char *what, Error e)
{
    static bool logged;
    char line[100];

    if (logged)
        return;
    logged = true;
    snprintf(line, sizeof line, "%s: %s", what, res2h_error_text(e));
    b2h_log(line);
}

static void close_grid(void)
{
    if (text)
        res2h_block_close(text);
    text = NULL;
    cells = NULL;
}

void screen_open_again(void)
{
    int64_t columns = 0, rows = 0;
    uint64_t size;
    void *memory;

    while (res2h_stream_read(changes, &(char){ 0 }, 1, NULL, 0) == OK)
        ;
    close_grid();
    draw_all = true;
    shown = (TerminalCursor){ .column = -1 };
    if (res2h_db_get_int(settings, "text_columns", &columns) != OK || columns == 0 ||
        res2h_db_get_int(settings, "text_rows", &rows) != OK || rows == 0) {
        screen_columns = COLUMNS_WITHOUT;
        screen_rows = ROWS_WITHOUT;
        return;
    }
    screen_columns = (int)columns;
    screen_rows = (int)rows;

    Error e = res2h_block_open(TEXT, OPEN_WRITE, &text);

    if (e == OK)
        e = res2h_block_size(text, &size);
    /* The screen got another size in the middle of this: `changes` is ready again. */
    if (e == OK && size != (uint64_t)columns * (uint64_t)rows * sizeof(TextCell))
        e = ERROR_GONE;
    if (e == OK)
        e = res2h_block_map(text, &memory);
    if (e == OK) {
        cells = memory;
        return;
    }
    close_grid();
    if (e != ERROR_GONE)
        log_fault(TEXT, e);
}

Error screen_open(void)
{
    make_colors();

    Error e = res2h_db_open(SETTINGS, OPEN_WRITE, &settings, NULL, 0);

    /* Another size, or another grid, is a change of all the keys. */
    if (e == OK)
        e = res2h_db_subscribe(settings, "text_columns", &changes);
    if (e == OK)
        screen_open_again();
    return e;
}

Handle *screen_changes(void)
{
    return HANDLE(changes);
}

static void save_settings(Error e)
{
    if (e == OK)
        e = res2h_flush(HANDLE(settings), NULL);
    if (e != OK)
        log_fault(SETTINGS, e);
}

void screen_show(void)
{
    save_settings(res2h_db_set_bool(settings, "text_mode", true));
}

/* ---- Drawing ---- */

static void draw_cells(const TerminalCell *from, int terminal_columns, int columns, int first, int last)
{
    for (int row = first; row <= last; row++)
        for (int column = 0; column < columns; column++) {
            const TerminalCell *cell = &from[row * terminal_columns + column];

            cells[row * screen_columns + column] = (TextCell){
                .character = cell->character <= 0xFFFF ? (uint16_t)cell->character : OTHER_CHARACTER,
                .ink = screen_color[cell->ink],
                .paper = screen_color[cell->paper],
            };
        }

    Error e = res2h_flush(HANDLE(text), NULL);

    if (e == ERROR_GONE) /* another size: `changes` says so too */
        close_grid();
    else if (e != OK)
        log_fault(TEXT, e);
}

static void draw_cursor(Terminal *terminal)
{
    TerminalCursor now;

    terminal_cursor(terminal, &now);
    if (now.column == shown.column && now.row == shown.row && now.visible == shown.visible)
        return;
    shown = now;

    Error e = res2h_db_set_int(settings, "text_cursor_column", now.column);

    if (e == OK)
        e = res2h_db_set_int(settings, "text_cursor_row", now.row);
    if (e == OK)
        e = res2h_db_set_bool(settings, "text_cursor_visible", now.visible);
    save_settings(e);
}

void screen_draw(Terminal *terminal, int columns, int rows)
{
    int first = 0, last = 0;

    if (!cells)
        return;

    bool changed = terminal_changed(terminal, &first, &last);

    /* The terminal may have another size, if there was no memory for this one. */
    if (draw_all) {
        first = 0;
        last = rows - 1;
    }
    if (last >= screen_rows)
        last = screen_rows - 1;
    if (changed || draw_all) {
        draw_all = false;
        draw_cells(terminal_cells(terminal), columns, columns < screen_columns ? columns : screen_columns, first, last);
    }
    if (cells)
        draw_cursor(terminal);
}

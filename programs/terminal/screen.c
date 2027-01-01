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
static ScreenPointer shown_pointer;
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

/* Both the terminal and the screen have this cell. */
static void draw_cell(const TerminalCell *from, int terminal_columns, int column, int row, bool exchanged)
{
    const TerminalCell *cell = &from[row * terminal_columns + column];
    uint8_t ink = screen_color[cell->ink], paper = screen_color[cell->paper];

    cells[row * screen_columns + column] = (TextCell){
        .character = cell->character <= 0xFFFF ? (uint16_t)cell->character : OTHER_CHARACTER,
        .ink = exchanged ? paper : ink,
        .paper = exchanged ? ink : paper,
    };
}

/* Shows what was drawn. */
static void flush_cells(void)
{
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

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

void screen_draw(Terminal *terminal, int columns, int rows, ScreenPointer pointer)
{
    int first = 0, last = -1;

    if (!cells)
        return;

    terminal_changed(terminal, &first, &last);
    if (draw_all) {
        first = 0;
        last = rows - 1;
        shown_pointer.visible = false;
    }
    draw_all = false;

    /* The terminal may have another size than the screen, if there was no memory for this one. */
    int both_columns = smaller(columns, screen_columns), both_rows = smaller(rows, screen_rows);

    last = smaller(last, both_rows - 1);
    if (pointer.column >= both_columns || pointer.row >= both_rows)
        pointer.visible = false;

    bool moved = pointer.visible != shown_pointer.visible ||
                 (pointer.visible && (pointer.column != shown_pointer.column || pointer.row != shown_pointer.row));

    if (first <= last || moved) {
        const TerminalCell *from = terminal_cells(terminal);

        for (int row = first; row <= last; row++)
            for (int column = 0; column < both_columns; column++)
                draw_cell(from, columns, column, row, false);
        if (shown_pointer.visible)
            draw_cell(from, columns, shown_pointer.column, shown_pointer.row, false);
        if (pointer.visible)
            draw_cell(from, columns, pointer.column, pointer.row, true);
        shown_pointer = pointer;
        flush_cells();
    }
    if (cells)
        draw_cursor(terminal);
}

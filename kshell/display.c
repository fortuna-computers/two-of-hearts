/* A grid of characters, drawn by the processor into a framebuffer. It knows nothing of who gave
 * the framebuffer, so that it also serves after a crash. Black is color 0. */
#include <string.h>

#include "internal.h"

/* The 16 colors of KshellColor; the others stay black. */
const Color display_palette[DISPLAY_COLORS] = {
    [COLOR_BLACK] = { 0x00, 0x00, 0x00 },      [COLOR_DARK_RED] = { 0xaa, 0x00, 0x00 },
    [COLOR_DARK_GREEN] = { 0x00, 0xaa, 0x00 }, [COLOR_BROWN] = { 0xaa, 0x55, 0x00 },
    [COLOR_DARK_BLUE] = { 0x00, 0x00, 0xaa },  [COLOR_DARK_MAGENTA] = { 0xaa, 0x00, 0xaa },
    [COLOR_DARK_CYAN] = { 0x00, 0xaa, 0xaa },  [COLOR_LIGHT_GRAY] = { 0xaa, 0xaa, 0xaa },
    [COLOR_DARK_GRAY] = { 0x55, 0x55, 0x55 },  [COLOR_RED] = { 0xff, 0x55, 0x55 },
    [COLOR_GREEN] = { 0x55, 0xff, 0x55 },      [COLOR_YELLOW] = { 0xff, 0xff, 0x55 },
    [COLOR_BLUE] = { 0x55, 0x55, 0xff },       [COLOR_MAGENTA] = { 0xff, 0x55, 0xff },
    [COLOR_CYAN] = { 0x55, 0xff, 0xff },       [COLOR_WHITE] = { 0xff, 0xff, 0xff },
};

/* ---- Pixels ---- */

static uint8_t *cell(const Display *d, unsigned column, unsigned row)
{
    return d->pixels + (size_t)row * FONT_HEIGHT * d->bytes_per_line + column * FONT_WIDTH;
}

static void draw(const Display *d, unsigned column, unsigned row, uint32_t character,
                 KshellColor color)
{
    const uint8_t *shape = font_shape(cable_can_show(character) ? character : '?');
    uint8_t *line = cell(d, column, row);

    for (unsigned y = 0; y < FONT_HEIGHT; y++, line += d->bytes_per_line)
        for (unsigned x = 0; x < FONT_WIDTH; x++)
            line[x] = shape[y] & (0x80 >> x) ? (uint8_t)color : COLOR_BLACK;
}

static void clear_row(const Display *d, unsigned row)
{
    uint8_t *line = cell(d, 0, row);

    for (unsigned y = 0; y < FONT_HEIGHT; y++, line += d->bytes_per_line)
        memset(line, COLOR_BLACK, d->columns * FONT_WIDTH);
}

/* Line by line: what is between the lines isn't the display's. */
static void scroll(const Display *d)
{
    uint8_t *to = cell(d, 0, 0), *from = cell(d, 0, 1);

    for (unsigned y = 0; y < (d->rows - 1) * FONT_HEIGHT; y++) {
        memmove(to, from, d->columns * FONT_WIDTH);
        to += d->bytes_per_line;
        from += d->bytes_per_line;
    }
    clear_row(d, d->rows - 1);
}

/* ---- The cursor: an inverted cell. What was there is kept, to put it back. ---- */

static uint8_t *cursor_cell(const Display *d)
{
    return cell(d, d->column < d->columns ? d->column : d->columns - 1, d->row);
}

static void show_cursor(Display *d)
{
    uint8_t *line = cursor_cell(d);
    uint8_t color = COLOR_NORMAL; /* of an empty cell */

    for (unsigned y = 0; y < FONT_HEIGHT; y++, line += d->bytes_per_line) {
        memcpy(d->under_cursor[y], line, FONT_WIDTH);
        for (unsigned x = 0; x < FONT_WIDTH; x++)
            if (line[x] != COLOR_BLACK)
                color = line[x];
    }
    line = cursor_cell(d);
    for (unsigned y = 0; y < FONT_HEIGHT; y++, line += d->bytes_per_line)
        for (unsigned x = 0; x < FONT_WIDTH; x++)
            line[x] = line[x] == COLOR_BLACK ? color : COLOR_BLACK;
}

static void hide_cursor(const Display *d)
{
    uint8_t *line = cursor_cell(d);

    for (unsigned y = 0; y < FONT_HEIGHT; y++, line += d->bytes_per_line)
        memcpy(line, d->under_cursor[y], FONT_WIDTH);
}

/* ---- Text ---- */

void display_open(Display *d, const Framebuffer *framebuffer, unsigned width, unsigned height)
{
    *d = (Display){
        .pixels = framebuffer->pixels,
        .bytes_per_line = framebuffer->bytes_per_line,
        .columns = width / FONT_WIDTH,
        .rows = height / FONT_HEIGHT,
    };
    for (unsigned y = 0; y < height; y++) /* also what is left over at the right and below */
        memset(d->pixels + (size_t)y * d->bytes_per_line, COLOR_BLACK, width);
    show_cursor(d);
}

static void start_next_row(Display *d)
{
    d->column = 0;
    if (d->row + 1 < d->rows)
        d->row++;
    else
        scroll(d);
}

void display_write(Display *d, KshellColor color, const char *text, size_t size)
{
    hide_cursor(d);
    for (size_t at = 0; at < size;) {
        uint32_t character;

        at += utf8_decode(text + at, size - at, &character);
        if (character == '\n') {
            start_next_row(d);
            continue;
        }
        if (d->column == d->columns)
            start_next_row(d);
        draw(d, d->column, d->row, character, color);
        d->column++;
    }
    show_cursor(d);
}

void display_move(Display *d, unsigned column, unsigned row)
{
    hide_cursor(d);
    d->column = column < d->columns ? column : d->columns - 1;
    d->row = row < d->rows ? row : d->rows - 1;
    show_cursor(d);
}

void display_move_in_line(Display *d, unsigned column)
{
    display_move(d, column, d->row);
}

void display_restart_line(Display *d)
{
    hide_cursor(d);
    clear_row(d, d->row);
    d->column = 0;
    show_cursor(d);
}

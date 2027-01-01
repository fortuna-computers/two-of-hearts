/* A grid of characters on a screen in the text mode: rows, wrapping, scrolling and the cursor.
 * It also serves after a crash, through the driver's own calls. */
#include "utilities/font.h"
#include "internal.h"
#include "log.h"

/* The cells given to the driver at once, on the stack. */
#define BATCH 32

/* ---- The driver: the device's calls, or after a crash the crash calls ---- */

/* ERROR_GONE is followed by the removal of the device. The display stays inside the grid, so
 * ERROR_BAD_REQUEST means that somebody ended the text mode, such as the action test_picture. */
static void report(Display *d, Error e)
{
    if (e == OK || e == ERROR_GONE || d->crashed || d->failed)
        return;
    d->failed = true;
    if (e == ERROR_BAD_REQUEST) {
        log_info("kshell", "%s shows something else now, until kshell is closed and opened again",
                 d->device->name);
        return;
    }
    log_error("kshell", "%s: cannot show text: %s", d->device->name, error_text(e));
}

static void write_cells(Display *d, unsigned column, unsigned row, const TextCell *cells,
                        unsigned count)
{
    report(d, d->crashed ? d->crashed->crash_write_text(column, row, cells, count)
                         : graphics_write_text(d->device, column, row, cells, count));
}

static void scroll(Display *d, unsigned rows)
{
    report(d, d->crashed ? d->crashed->crash_scroll_text(rows)
                         : graphics_scroll_text(d->device, rows));
}

/* After a full row it is on the last column. */
static void show_cursor(Display *d)
{
    unsigned column = d->column < d->columns ? d->column : d->columns - 1;

    report(d, d->crashed ? d->crashed->crash_place_cursor(column, d->row, true)
                         : graphics_place_cursor(d->device, column, d->row, true));
}

/* ---- Text ---- */

Error display_open(Display *d, Device *device)
{
    *d = (Display){ .device = device };

    Error e = graphics_open_text(device, &d->columns, &d->rows);

    if (e == OK)
        show_cursor(d);
    return e;
}

Error display_open_crashed(Display *d, const GraphicsDriver *driver)
{
    *d = (Display){ .crashed = driver };

    Error e = driver->crash_open_text ? driver->crash_open_text(&d->columns, &d->rows)
                                      : ERROR_NOT_SUPPORTED;

    if (e == OK)
        show_cursor(d);
    return e;
}

static void start_next_row(Display *d)
{
    d->column = 0;
    if (d->row + 1 < d->rows)
        d->row++;
    else
        scroll(d, 1);
}

/* The last `*count` cells before the cursor. */
static void flush(Display *d, const TextCell *cells, unsigned *count)
{
    if (*count > 0)
        write_cells(d, d->column - *count, d->row, cells, *count);
    *count = 0;
}

void display_write(Display *d, KshellColor color, const char *text, size_t size)
{
    TextCell cells[BATCH];
    unsigned count = 0;

    for (size_t at = 0; at < size;) {
        uint32_t character;

        at += utf8_decode(text + at, size - at, &character);
        if (character == '\n') {
            flush(d, cells, &count);
            start_next_row(d);
            continue;
        }
        if (d->column == d->columns)
            start_next_row(d);
        if (!cable_can_show(character) || character > 0xffff)
            character = '?';
        cells[count++] = (TextCell){ (uint16_t)character, (uint8_t)color, COLOR_BLACK };
        d->column++;
        if (count == BATCH || d->column == d->columns)
            flush(d, cells, &count);
    }
    flush(d, cells, &count);
    show_cursor(d);
}

void display_move(Display *d, unsigned column, unsigned row)
{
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
    TextCell cells[BATCH];

    for (unsigned i = 0; i < BATCH; i++)
        cells[i] = (TextCell){ ' ', COLOR_NORMAL, COLOR_BLACK };
    for (unsigned column = 0; column < d->columns; column += BATCH)
        write_cells(d, column, d->row, cells,
                    d->columns - column < BATCH ? d->columns - column : BATCH);
    d->column = 0;
    show_cursor(d);
}

void display_clear(Display *d)
{
    scroll(d, d->rows);
    display_move(d, 0, 0);
}

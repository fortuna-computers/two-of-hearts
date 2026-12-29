/* What a command prints is kept, and only shown when it ends. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"

#define TOO_LONG "\n(the rest didn't fit in %d KB)\n"
#define NUMBER_SIZE 11 /* of the longest int */

static_assert(KSHELL_OUTPUT_SIZE % 1024 == 0, "KSHELL_OUTPUT_SIZE must be whole KB");

/* The room after KSHELL_OUTPUT_SIZE is for that line, with any number, and its color. */
static char text[KSHELL_OUTPUT_SIZE + sizeof TOO_LONG + NUMBER_SIZE + 1];
static size_t size;
static KshellColor last_color = COLOR_NORMAL;
static bool cut, finished, show_end;

void output_clear(void)
{
    size = 0;
    last_color = COLOR_NORMAL;
    cut = finished = show_end = false;
}

void output_show_end(void)
{
    show_end = true;
}

OutputText output_text(void)
{
    return (OutputText){ .text = text, .size = size, .show_end = show_end };
}

size_t output_room(void)
{
    return cut || finished || size > KSHELL_OUTPUT_SIZE ? 0 : KSHELL_OUTPUT_SIZE - size;
}

static void set_color(KshellColor color)
{
    if (color == last_color)
        return;
    text[size++] = (char)(COLOR_MARK + color);
    last_color = color;
}

/* Only '\n' and the marks may be control characters. */
static void keep(size_t added)
{
    for (size_t end = size + added; size < end; size++)
        if ((unsigned char)text[size] < ' ' && text[size] != '\n')
            text[size] = '?';
}

/* Drops the beginning of a character whose end didn't fit. */
static size_t whole_characters(const char *from, size_t length)
{
    size_t last = utf8_previous(from, length);

    return length > 0 && utf8_size((unsigned char)from[last]) > length - last ? last : length;
}

void kshell_print(KshellColor color, const char *format, ...)
{
    va_list args;

    if (cut || finished)
        return;
    if (color != last_color && size >= KSHELL_OUTPUT_SIZE) {
        cut = true;
        return;
    }
    set_color(color);

    size_t room = KSHELL_OUTPUT_SIZE - size;
    va_start(args, format);
    int length = vsnprintf(text + size, room + 1, format, args);
    va_end(args);
    if (length < 0)
        return;
    cut = (size_t)length > room;
    keep(cut ? whole_characters(text + size, room) : (size_t)length);
}

void kshell_print_from(size_t (*fill)(char *buf, size_t size))
{
    if (cut || finished || size >= KSHELL_OUTPUT_SIZE)
        return;
    set_color(COLOR_NORMAL);
    keep(fill(text + size, KSHELL_OUTPUT_SIZE - size));
}

void output_finish(void)
{
    if (finished)
        return;
    finished = true;
    if (cut) {
        bool line_ended = size > 0 && text[size - 1] == '\n';

        set_color(COLOR_DIM);
        size += (size_t)snprintf(text + size, sizeof text - size, &TOO_LONG[line_ended],
                                 KSHELL_OUTPUT_SIZE / 1024);
    } else if (size > 0 && text[size - 1] != '\n') {
        text[size++] = '\n';
    }
}

/* ---- Rows ---- */

size_t text_row(const char *from_text, size_t text_size, size_t from, unsigned columns, size_t *end)
{
    unsigned column = 0;
    size_t at = from;

    while (at < text_size) {
        if (from_text[at] == '\n') {
            *end = at;
            return at + 1;
        }
        if (is_color_mark(from_text[at])) {
            at++;
            continue;
        }
        if (column++ == columns)
            break;
        at = utf8_next(from_text, text_size, at);
    }
    *end = at;
    return at;
}

unsigned text_count_rows(const char *from_text, size_t text_size, unsigned columns)
{
    unsigned rows = 0;
    size_t end;

    for (size_t at = 0; at < text_size; rows++)
        at = text_row(from_text, text_size, at, columns, &end);
    return rows;
}

static KshellColor color_at(const char *from_text, size_t at)
{
    while (at > 0)
        if (is_color_mark(from_text[--at]))
            return (KshellColor)(from_text[at] - COLOR_MARK);
    return COLOR_NORMAL;
}

void text_show(const char *from_text, size_t from, size_t to)
{
    KshellColor color = color_at(from_text, from);

    while (from < to) {
        size_t end = from;

        while (end < to && !is_color_mark(from_text[end]))
            end++;
        if (end > from)
            view_write(color, from_text + from, end - from);
        if (end < to)
            color = (KshellColor)(from_text[end++] - COLOR_MARK);
        from = end;
    }
}

void text_show_end(const char *from_text, size_t text_size, unsigned columns, unsigned rows)
{
    unsigned total = text_count_rows(from_text, text_size, columns);
    size_t from = 0, end;

    for (; total > rows; total--)
        from = text_row(from_text, text_size, from, columns, &end);
    text_show(from_text, from, text_size);
}

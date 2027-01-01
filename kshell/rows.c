/* A text with colors, divided into the rows of the screen. See view.h. The program `shell` is built with it too. */
#include "utilities/utf8.h"
#include "view.h"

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

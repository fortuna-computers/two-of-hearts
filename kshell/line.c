#include "line.h"

#include <string.h>

#include "utilities/utf8.h"

void line_set(KshellLine *line, const char *text)
{
    size_t size = strlen(text);

    if (size > LINE_BYTES)
        size = LINE_BYTES;
    *line = (KshellLine){ .size = size, .cursor = size };
    memcpy(line->text, text, size);
}

bool line_replace(KshellLine *line, size_t from, const char *text, size_t size)
{
    size_t kept = line->size - (line->cursor - from);

    if (size > LINE_BYTES - kept)
        return false;
    memmove(line->text + from + size, line->text + line->cursor, line->size - line->cursor + 1);
    memcpy(line->text + from, text, size);
    line->size = kept + size;
    line->cursor = from + size;
    return true;
}

bool line_insert(KshellLine *line, const char *text, size_t size)
{
    return line_replace(line, line->cursor, text, size);
}

/* False if there is nothing there. */
static bool remove_part(KshellLine *line, size_t from, size_t to)
{
    if (from == to)
        return false;
    memmove(line->text + from, line->text + to, line->size - to + 1);
    line->size -= to - from;
    line->cursor = from;
    return true;
}

bool line_key(KshellLine *line, KshellKey key)
{
    size_t before = utf8_previous(line->text, line->cursor);
    size_t after = utf8_next(line->text, line->size, line->cursor);
    char bytes[4];

    switch (key) {
    case KEY_LEFT:
        line->cursor = before;
        return false;
    case KEY_RIGHT:
        line->cursor = after;
        return false;
    case KEY_HOME:
        line->cursor = 0;
        return false;
    case KEY_END:
        line->cursor = line->size;
        return false;
    case KEY_BACKSPACE:
        return remove_part(line, before, line->cursor);
    case KEY_DELETE:
        return remove_part(line, line->cursor, after);
    case KEY_CTRL('U'):
        return remove_part(line, 0, line->size);
    default:
        if (key < ' ' || key >= KEY_ENTER)
            return false;
        return line_insert(line, bytes, utf8_encode(key, bytes));
    }
}

static unsigned count_columns(const char *text, size_t from, size_t to)
{
    unsigned columns = 0;

    for (; from < to; columns++)
        from = utf8_next(text, to, from);
    return columns;
}

unsigned line_visible(KshellLine *line, unsigned width, size_t *end)
{
    if (line->first > line->cursor)
        line->first = line->cursor;
    /* The cursor needs a column of its own, also after the last character. */
    while (count_columns(line->text, line->first, line->cursor) >= width)
        line->first = utf8_next(line->text, line->size, line->first);
    /* No room is left empty at the right while something is hidden at the left. */
    while (line->first > 0 && count_columns(line->text, line->first, line->size) + 1 < width)
        line->first = utf8_previous(line->text, line->first);

    *end = line->first;
    for (unsigned i = 0; i < width && *end < line->size; i++)
        *end = utf8_next(line->text, line->size, *end);
    return count_columns(line->text, line->first, line->cursor);
}

void line_show_after(KshellLine *line, unsigned before)
{
    size_t end;
    /* The last column stays empty: some terminals already go to the next line there. */
    unsigned column = line_visible(line, view_columns() - before - 1, &end);

    if (line->hidden)
        for (unsigned i = count_columns(line->text, line->first, end); i > 0; i--)
            view_print(COLOR_NORMAL, "*");
    else
        view_write(COLOR_NORMAL, line->text + line->first, end - line->first);
    view_move_in_line(before + column);
}

void line_show(KshellLine *line, KshellColor color, const char *prompt)
{
    view_restart_line();
    view_print(color, prompt);
    line_show_after(line, count_columns(prompt, 0, strlen(prompt)));
}

/* ---- History ---- */

/* n is 1 for the newest one. */
static char *history_line(KshellHistory *h, unsigned n)
{
    return h->lines[(h->newest + KSHELL_HISTORY_LINES - (n - 1)) % KSHELL_HISTORY_LINES];
}

void history_add(KshellHistory *h, const char *text)
{
    h->browsing = 0;
    if (text[strspn(text, " ")] == '\0')
        return;
    if (h->count > 0 && strcmp(history_line(h, 1), text) == 0)
        return;
    h->newest = (h->newest + 1) % KSHELL_HISTORY_LINES;
    if (h->count < KSHELL_HISTORY_LINES)
        h->count++;
    strcpy(history_line(h, 1), text);
}

void history_up(KshellHistory *h, KshellLine *line)
{
    if (h->browsing == h->count)
        return;
    if (h->browsing == 0)
        strcpy(h->draft, line->text);
    h->browsing++;
    line_set(line, history_line(h, h->browsing));
}

void history_down(KshellHistory *h, KshellLine *line)
{
    if (h->browsing == 0)
        return;
    h->browsing--;
    line_set(line, h->browsing ? history_line(h, h->browsing) : h->draft);
}

void history_changed(KshellHistory *h)
{
    h->browsing = 0;
}

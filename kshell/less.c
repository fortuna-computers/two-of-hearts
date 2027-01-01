/* The mode that shows a text longer than the screen. */
#include "less.h"

#include <stdio.h>
#include <string.h>

#include "utilities/utf8.h"

/* ---- Rows ---- */

static unsigned last_top(const Less *less)
{
    return less->total > less->page ? less->total - less->page : 0;
}

static void move_to(Less *less, unsigned row)
{
    less->top = row < last_top(less) ? row : last_top(less);
}

/* Where this row begins in the text. Always from the first one: it is fast enough. */
static size_t row_start(const Less *less, unsigned row)
{
    size_t at = 0, end;

    while (row-- > 0 && at < less->size)
        at = text_row(less->text, less->size, at, less->columns, &end);
    return at;
}

/* The row that has this byte. */
static unsigned row_of(const Less *less, size_t byte)
{
    size_t at = 0, end;

    for (unsigned row = 0;; row++) {
        at = text_row(less->text, less->size, at, less->columns, &end);
        if (at > byte || at >= less->size)
            return row;
    }
}

void less_open(Less *less, const char *text, size_t size, unsigned columns, unsigned rows,
               bool at_end)
{
    *less = (Less){ .text = text, .size = size, .columns = columns, .page = rows - 1 };
    less->total = text_count_rows(text, size, columns);
    if (at_end)
        less->top = last_top(less);
}

void less_resize(Less *less, unsigned columns, unsigned rows)
{
    size_t at = row_start(less, less->top);

    less->columns = columns;
    less->page = rows - 1;
    less->total = text_count_rows(less->text, less->size, columns);
    move_to(less, row_of(less, at));
}

/* ---- Searching ---- */

/* Where the wanted text ends if it is here, or 0. Changes of color inside it don't matter. */
static size_t match(const Less *less, size_t at)
{
    const char *wanted = less->search.text;

    for (; *wanted; at++) {
        if (at >= less->size)
            return 0;
        if (is_color_mark(less->text[at]))
            continue;
        if (less->text[at] != *wanted++)
            return 0;
    }
    return at;
}

static bool search_between(Less *less, size_t from, size_t to)
{
    for (size_t at = from; at < to; at++) {
        size_t end = is_color_mark(less->text[at]) ? 0 : match(less, at);

        if (end > 0) {
            less->found = at;
            less->found_end = end;
            move_to(less, row_of(less, at));
            return true;
        }
    }
    return false;
}

/* To the end, and then from the beginning. */
static void search(Less *less, size_t from)
{
    if (less->search.size == 0)
        return;
    if (search_between(less, from, less->size))
        return;
    if (search_between(less, 0, from)) {
        less->message = "found from the top";
        return;
    }
    less->found = less->found_end = 0;
    less->message = "not found";
}

/* After what was found, unless one has moved away from it. */
static void search_again(Less *less)
{
    size_t from = row_start(less, less->top);

    if (less->found_end > 0 && less->found >= from &&
        less->found < row_start(less, less->top + less->page))
        from = less->found + 1;
    search(less, from);
}

/* ---- Keys ---- */

static void type_search(Less *less, KshellKey key)
{
    if (key == KEY_ESCAPE) {
        less->typing = false;
        line_set(&less->search, "");
        less->found = less->found_end = 0;
    } else if (key == KEY_ENTER) {
        less->typing = false;
        search(less, row_start(less, less->top));
    } else {
        line_key(&less->search, key);
    }
}

bool less_key(Less *less, KshellKey key)
{
    less->message = NULL;
    if (key == KEY_SCRIPT)
        return false;
    if (less->typing) {
        type_search(less, key);
        return true;
    }
    switch (key) {
    case KEY_UP:
        move_to(less, less->top > 0 ? less->top - 1 : 0);
        break;
    case KEY_DOWN:
        move_to(less, less->top + 1);
        break;
    case KEY_PAGE_UP:
        move_to(less, less->top > less->page ? less->top - less->page : 0);
        break;
    case KEY_PAGE_DOWN:
        move_to(less, less->top + less->page);
        break;
    case KEY_HOME:
        move_to(less, 0);
        break;
    case KEY_END:
        move_to(less, last_top(less));
        break;
    case '/':
        less->typing = true;
        line_set(&less->search, "");
        break;
    case 'n':
        search_again(less);
        break;
    case 'q':
    case KEY_ESCAPE:
        return false;
    default:
        break;
    }
    return true;
}

/* ---- Showing ---- */

static size_t limit(size_t value, size_t from, size_t to)
{
    return value < from ? from : value > to ? to : value;
}

static void show_row(const Less *less, size_t from, size_t to)
{
    size_t found = limit(less->found, from, to), found_end = limit(less->found_end, from, to);

    text_show(less->text, from, found);
    for (size_t at = found; at < found_end; at++) /* in one color, without the marks */
        if (!is_color_mark(less->text[at])) {
            size_t end = at;

            while (end < found_end && !is_color_mark(less->text[end]))
                end++;
            view_write(COLOR_FOUND, less->text + at, end - at);
            at = end - 1;
        }
    text_show(less->text, found_end, to);
}

static void show_status(Less *less)
{
    char status[160];
    unsigned last = less->top + less->page;

    if (less->typing) {
        line_show(&less->search, COLOR_TITLE, "/");
        return;
    }
    int size = snprintf(status, sizeof status,
                        "%u-%u of %u%s%s  arrows, Page Up/Down, Home, End, / search, n next, q quit",
                        less->top + 1, last < less->total ? last : less->total, less->total,
                        less->message ? ", " : "", less->message ? less->message : "");
    if (size >= (int)less->columns) /* the last column stays empty, as in line_show */
        size = (int)less->columns - 1;
    if (size >= (int)sizeof status)
        size = (int)sizeof status - 1;
    view_write(COLOR_TITLE, status, (size_t)size);
}

void less_show(Less *less)
{
    size_t at = row_start(less, less->top), end;

    for (unsigned row = 0; row < less->page; row++) {
        view_move(0, row);
        view_restart_line(); /* before the text: after a full row it would erase its last one */
        if (at < less->size) {
            size_t next = text_row(less->text, less->size, at, less->columns, &end);

            show_row(less, at, end);
            at = next;
        }
    }
    view_move(0, less->page);
    view_restart_line();
    show_status(less);
}

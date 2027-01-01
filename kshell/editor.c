/* The editor: a text, what the keys do to it, and its screen. It knows nothing of files. */
#include "editor.h"

#include <stdio.h>
#include <string.h>

#include "cable-codes.h"
#include "platform.h"
#include "utilities/utf8.h"

#define TAB_WIDTH 4
#define LEAST_GROWTH 4096

static void say(Editor *e, const char *text)
{
    snprintf(e->message, sizeof e->message, "%s", text);
}

static unsigned page(const Editor *e)
{
    return e->rows - 1;
}

/* ---- Lines and characters ---- */

static unsigned count_line_ends(const char *text, size_t size)
{
    const char *end = text + size;
    unsigned count = 0;

    while (size > 0 && (text = memchr(text, '\n', size)) != NULL) {
        count++;
        text++;
        size = (size_t)(end - text);
    }
    return count;
}

/* Is there a "\r\n" here? It counts as one character. */
static bool is_long_end(const Editor *e, size_t at)
{
    return at + 1 < e->size && e->text[at] == '\r' && e->text[at + 1] == '\n';
}

static size_t next(const Editor *e, size_t at)
{
    return is_long_end(e, at) ? at + 2 : utf8_next(e->text, e->size, at);
}

static size_t previous(const Editor *e, size_t at)
{
    return at >= 2 && is_long_end(e, at - 2) ? at - 2 : utf8_previous(e->text, at);
}

static size_t line_start(const Editor *e, size_t at)
{
    while (at > 0 && e->text[at - 1] != '\n')
        at--;
    return at;
}

/* Where the line that begins here ends, without its line end. */
static size_t line_end(const Editor *e, size_t start)
{
    const char *end = start < e->size ? memchr(e->text + start, '\n', e->size - start) : NULL;

    if (!end)
        return e->size;
    size_t at = (size_t)(end - e->text);
    return at > start && is_long_end(e, at - 1) ? at - 1 : at;
}

/* Where the line after the one that begins here does, or the end of the text if it is the last. */
static size_t next_line(const Editor *e, size_t start)
{
    return next(e, line_end(e, start));
}

/* The columns that this character takes in this column. */
static unsigned width_of(char first, unsigned column)
{
    return first == '\t' ? TAB_WIDTH - column % TAB_WIDTH : 1;
}

static unsigned column_of(const Editor *e, size_t at)
{
    unsigned column = 0;

    for (size_t i = line_start(e, at); i < at; i = utf8_next(e->text, e->size, i))
        column += width_of(e->text[i], column);
    return column;
}

/* ---- Moving ---- */

static unsigned smaller(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

/* The top of the last page that has no empty rows. */
static unsigned last_top_line(const Editor *e)
{
    return e->lines > page(e) ? e->lines - page(e) + 1 : 1;
}

static void go_to(Editor *e, size_t at)
{
    if (at >= e->cursor)
        e->line += count_line_ends(e->text + e->cursor, at - e->cursor);
    else
        e->line -= count_line_ends(e->text + at, e->cursor - at);
    e->cursor = at;
}

/* To the wanted column of the line that begins here, or its end if it is shorter. */
static void go_to_wanted_column(Editor *e, size_t start)
{
    size_t at = start, end = line_end(e, start);
    unsigned column = 0;

    while (at < end) {
        column += width_of(e->text[at], column);
        if (column > e->wanted_column)
            break;
        at = utf8_next(e->text, end, at);
    }
    go_to(e, at);
}

static void move_up(Editor *e, unsigned lines)
{
    size_t start = line_start(e, e->cursor);

    if (e->line == 1)
        return;
    for (; lines > 0 && start > 0; lines--)
        start = line_start(e, start - 1);
    go_to_wanted_column(e, start);
}

static void move_down(Editor *e, unsigned lines)
{
    size_t start = line_start(e, e->cursor);

    if (e->line == e->lines)
        return;
    if (lines > e->lines - e->line)
        lines = e->lines - e->line;
    for (; lines > 0; lines--)
        start = next_line(e, start);
    go_to_wanted_column(e, start);
}

static void page_up(Editor *e)
{
    move_up(e, page(e));
    e->top_line = e->top_line > page(e) ? e->top_line - page(e) : 1;
}

static void page_down(Editor *e)
{
    unsigned top_line = smaller(e->top_line + page(e), last_top_line(e));

    move_down(e, page(e));
    if (top_line > e->top_line)
        e->top_line = top_line;
}

/* ---- What shows ---- */

/* A line just outside comes in alone; one far away, to the middle. */
static void follow_line(Editor *e)
{
    unsigned bottom = e->top_line + page(e) - 1;

    if (e->line + 1 == e->top_line)
        e->top_line--;
    else if (e->line == bottom + 1)
        e->top_line++;
    else if (e->line < e->top_line || e->line > bottom)
        e->top_line = smaller(e->line > page(e) / 2 ? e->line - page(e) / 2 : 1, last_top_line(e));

    e->top = line_start(e, e->cursor);
    for (unsigned line = e->line; line > e->top_line; line--)
        e->top = line_start(e, e->top - 1);
}

/* Does this line go on after the last column? */
static bool goes_on(const Editor *e, size_t start)
{
    size_t end = line_end(e, start);
    unsigned column = 0;

    for (size_t at = start; at < end && column <= e->left + e->columns;
         at = utf8_next(e->text, end, at))
        column += width_of(e->text[at], column);
    return column > e->left + e->columns;
}

/* The first and the last column don't count when they have a "<" or ">". */
static void follow_column(Editor *e)
{
    size_t start = line_start(e, e->cursor);
    unsigned step = e->columns / 3;

    while (e->column >= e->left + e->columns - goes_on(e, start))
        e->left += step;
    while (e->left > 0 && e->column <= e->left)
        e->left = e->left > step ? e->left - step : 0;
}

/* After the cursor moved or the text changed. */
static void follow_cursor(Editor *e)
{
    e->column = column_of(e, e->cursor);
    follow_line(e);
    follow_column(e);
}

/* ---- Changing the text ---- */

/* Makes room for this many bytes. False, and nothing changes: they don't fit. */
static bool reserve(char **memory, size_t used, size_t *capacity, size_t wanted)
{
    size_t larger = *capacity + (*capacity / 2 > LEAST_GROWTH ? *capacity / 2 : LEAST_GROWTH);

    if (wanted <= *capacity)
        return true;
    if (wanted > EDITOR_LONGEST)
        return false;
    if (larger < wanted)
        larger = wanted;
    if (larger > EDITOR_LONGEST)
        larger = EDITOR_LONGEST;
    if (mem_free_size() < MEMORY_KEPT_FREE + larger)
        return false;
    char *copy = mem_alloc(larger);
    if (!copy)
        return false;
    if (used > 0)
        memcpy(copy, *memory, used);
    mem_free(*memory);
    *memory = copy;
    *capacity = larger;
    return true;
}

static bool reserve_text(Editor *e, size_t more)
{
    if (reserve(&e->text, e->size, &e->capacity, e->size + more))
        return true;
    say(e, "no more fits");
    return false;
}

/* These many line ends came or went, in the cursor's line. */
static void note_change(Editor *e, unsigned line_ends)
{
    e->changed = true;
    if (line_ends > 0 || (e->changed_line > 0 && e->changed_line != e->line))
        e->all_changed = true;
    e->changed_line = e->line;
}

/* At the cursor, which goes after it. */
static void insert(Editor *e, const char *bytes, size_t size)
{
    unsigned line_ends = count_line_ends(bytes, size);

    if (!reserve_text(e, size))
        return;
    memmove(e->text + e->cursor + size, e->text + e->cursor, e->size - e->cursor);
    memcpy(e->text + e->cursor, bytes, size);
    e->size += size;
    e->cursor += size;
    e->line += line_ends;
    e->lines += line_ends;
    note_change(e, line_ends);
}

/* The cursor goes there. */
static void remove_part(Editor *e, size_t from, size_t to)
{
    if (from == to)
        return;
    unsigned line_ends = count_line_ends(e->text + from, to - from);

    go_to(e, from);
    memmove(e->text + from, e->text + to, e->size - to);
    e->size -= to - from;
    e->lines -= line_ends;
    if (from > 0 && is_long_end(e, from - 1)) /* what was between a '\r' and a '\n' went */
        e->cursor--;
    note_change(e, line_ends);
}

/* As in the first line. */
static const char *own_line_end(const Editor *e)
{
    return is_long_end(e, line_end(e, 0)) ? "\r\n" : "\n";
}

static void insert_line_end(Editor *e)
{
    const char *end = own_line_end(e);

    insert(e, end, strlen(end));
}

static void cut_line(Editor *e)
{
    size_t start = line_start(e, e->cursor), end = next_line(e, start);
    size_t kept = e->cutting ? e->cut_size : 0;

    if (start == end)
        return;
    if (!reserve(&e->cut, kept, &e->cut_capacity, kept + end - start)) {
        say(e, "no more fits");
        return;
    }
    memcpy(e->cut + kept, e->text + start, end - start);
    e->cut_size = kept + end - start;
    e->cutting = true;
    remove_part(e, start, end);
}

/* What was the last line may have no line end: it gets one if another line follows it now. */
static void paste(Editor *e)
{
    size_t start = line_start(e, e->cursor);

    if (e->cut_size == 0)
        return;
    bool needs_end = e->cut[e->cut_size - 1] != '\n' && start < e->size;
    if (!reserve_text(e, e->cut_size + (needs_end ? strlen(own_line_end(e)) : 0)))
        return;
    go_to(e, start);
    insert(e, e->cut, e->cut_size);
    if (needs_end)
        insert_line_end(e);
}

/* ---- Searching ---- */

/* Goes to the first place that begins between these two. */
static bool search_between(Editor *e, size_t from, size_t to)
{
    const char *wanted = e->search.text;
    size_t size = e->search.size;

    if (e->size < size)
        return false;
    if (to > e->size - size + 1)
        to = e->size - size + 1;
    while (from < to) {
        const char *first = memchr(e->text + from, wanted[0], to - from);

        if (!first)
            return false;
        from = (size_t)(first - e->text);
        if (memcmp(first, wanted, size) == 0) {
            go_to(e, from);
            return true;
        }
        from++;
    }
    return false;
}

static void search(Editor *e)
{
    size_t from = next(e, e->cursor);

    if (e->search.size == 0 || search_between(e, from, e->size))
        return;
    say(e, search_between(e, 0, from) ? "found from the top" : "not found");
}

/* ---- Keys ---- */

static void key_in_search(Editor *e, KshellKey key)
{
    if (key != KEY_ENTER && key != KEY_ESCAPE) {
        line_key(&e->search, key);
        return;
    }
    e->mode = EDITOR_TYPING;
    if (key == KEY_ENTER)
        search(e);
}

static EditorWish key_in_question(Editor *e, KshellKey key)
{
    if (key == 'n' || key == KEY_ESCAPE)
        e->mode = EDITOR_TYPING;
    return key == 'y' ? EDITOR_LEAVE : EDITOR_GOES_ON;
}

static bool is_character(KshellKey key)
{
    return key >= ' ' && key < KEY_ENTER && !(key >= 0x7f && key < 0xa0);
}

/* The keys that change the text. False: it isn't one. */
static bool key_to_change(Editor *e, KshellKey key)
{
    char bytes[4];

    switch (key) {
    case KEY_ENTER:
    case KEY_TAB:
    case KEY_BACKSPACE:
    case KEY_DELETE:
    case KEY_CTRL('K'):
    case KEY_CTRL('U'):
        break;
    default:
        if (!is_character(key))
            return false;
    }
    if (e->read_only) {
        say(e, "read only");
        return true;
    }
    switch (key) {
    case KEY_ENTER:
        insert_line_end(e);
        break;
    case KEY_TAB:
        insert(e, "\t", 1);
        break;
    case KEY_BACKSPACE:
        remove_part(e, previous(e, e->cursor), e->cursor);
        break;
    case KEY_DELETE:
        remove_part(e, e->cursor, next(e, e->cursor));
        break;
    case KEY_CTRL('K'):
        cut_line(e);
        break;
    case KEY_CTRL('U'):
        paste(e);
        break;
    default:
        insert(e, bytes, utf8_encode(key, bytes));
    }
    return true;
}

static void key_to_move(Editor *e, KshellKey key)
{
    switch (key) {
    case KEY_LEFT:
        go_to(e, previous(e, e->cursor));
        break;
    case KEY_RIGHT:
        go_to(e, next(e, e->cursor));
        break;
    case KEY_HOME:
        go_to(e, line_start(e, e->cursor));
        break;
    case KEY_END:
        go_to(e, line_end(e, line_start(e, e->cursor)));
        break;
    case KEY_UP:
        move_up(e, 1);
        break;
    case KEY_DOWN:
        move_down(e, 1);
        break;
    case KEY_PAGE_UP:
        page_up(e);
        break;
    case KEY_PAGE_DOWN:
        page_down(e);
        break;
    default:
        break;
    }
}

static bool keeps_wanted_column(KshellKey key)
{
    return key == KEY_UP || key == KEY_DOWN || key == KEY_PAGE_UP || key == KEY_PAGE_DOWN;
}

static EditorWish key_in_text(Editor *e, KshellKey key)
{
    if (key != KEY_CTRL('K'))
        e->cutting = false;
    switch (key) {
    case KEY_CTRL('S'):
        if (!e->read_only)
            return EDITOR_SAVE;
        say(e, "read only");
        break;
    case KEY_CTRL('Q'):
        if (!e->changed)
            return EDITOR_LEAVE;
        e->mode = EDITOR_ASKING;
        break;
    case KEY_CTRL('F'):
        e->mode = EDITOR_SEARCHING;
        e->search.cursor = e->search.size;
        break;
    default:
        if (!key_to_change(e, key))
            key_to_move(e, key);
    }
    return EDITOR_GOES_ON;
}

EditorWish editor_key(Editor *e, KshellKey key)
{
    EditorWish wish = EDITOR_GOES_ON;

    e->message[0] = '\0';
    if (e->mode == EDITOR_ASKING)
        return key_in_question(e, key);
    if (e->mode == EDITOR_SEARCHING)
        key_in_search(e, key);
    else
        wish = key_in_text(e, key);
    follow_cursor(e);
    if (!keeps_wanted_column(key))
        e->wanted_column = e->column;
    return wish;
}

/* ---- Opening ---- */

void editor_open(Editor *e, const char *name, char *text, size_t size, unsigned columns,
                 unsigned rows)
{
    *e = (Editor){
        .name = name, .text = text, .size = size, .capacity = size, .columns = columns,
        .rows = rows, .line = 1, .lines = 1 + count_line_ends(text, size), .top_line = 1,
        .all_changed = true,
    };
}

void editor_close(Editor *e)
{
    mem_free(e->text);
    mem_free(e->cut);
    e->text = e->cut = NULL;
}

void editor_resize(Editor *e, unsigned columns, unsigned rows)
{
    e->columns = columns;
    e->rows = rows;
    e->all_changed = true;
    follow_cursor(e);
}

void editor_go_to_line(Editor *e, unsigned line)
{
    size_t at = 0;

    for (unsigned i = 1; i < line && i < e->lines; i++)
        at = next_line(e, at);
    go_to(e, at);
    e->wanted_column = 0;
    follow_cursor(e);
}

/* ---- Showing ---- */

/* Characters on their way to the screen, all in one color. */
typedef struct {
    char bytes[64];
    size_t used;
} Piece;

static void piece_show(Piece *p, KshellColor color)
{
    if (p->used > 0)
        view_write(color, p->bytes, p->used);
    p->used = 0;
}

/* Adds the character that begins this text, in one column, and returns its bytes. */
static size_t piece_add(Piece *p, KshellColor color, const char *text, size_t size)
{
    uint32_t character;
    size_t bytes = utf8_decode(text, size, &character);

    if (p->used + 4 > sizeof p->bytes)
        piece_show(p, color);
    if (cable_can_show(character)) {
        memcpy(p->bytes + p->used, text, bytes);
        p->used += bytes;
    } else {
        p->bytes[p->used++] = character == '\t' ? ' ' : '?';
    }
    return bytes;
}

/* The line that begins here, in the present row of the screen, which is empty. */
static void show_line(const Editor *e, size_t start)
{
    size_t end = line_end(e, start);
    bool before = e->left > 0 && start < end, after = goes_on(e, start);
    unsigned first = e->left + before, last = e->left + e->columns - after; /* without the marks */
    unsigned column = 0;
    Piece piece = { .used = 0 };

    if (before)
        view_print(COLOR_DIM, "<");
    for (size_t at = start; at < end && column < last; at = utf8_next(e->text, end, at)) {
        for (unsigned width = width_of(e->text[at], column); width > 0; width--, column++)
            if (column >= first && column < last)
                piece_add(&piece, COLOR_NORMAL, e->text + at, end - at);
    }
    piece_show(&piece, COLOR_NORMAL);
    if (after)
        view_print(COLOR_DIM, ">");
}

/* All the rows of the text, or only the one that changed. */
static void show_text(Editor *e)
{
    bool all = e->all_changed || e->top != e->shown_top || e->left != e->shown_left;
    size_t at = e->top;

    for (unsigned row = 0; row < page(e); row++) {
        unsigned line = e->top_line + row;

        if (all || line == e->changed_line) {
            view_move(0, row);
            view_restart_line();
            if (line <= e->lines)
                show_line(e, at);
        }
        if (line < e->lines)
            at = next_line(e, at);
    }
    e->all_changed = false;
    e->changed_line = 0;
    e->shown_top = e->top;
    e->shown_left = e->left;
}

/* Adds to the last row, up to its last column, which stays empty as in line_show. */
static void add_to_status(const Editor *e, unsigned *column, const char *text)
{
    size_t size = strlen(text);
    Piece piece = { .used = 0 };

    for (size_t at = 0; at < size && *column + 1 < e->columns; ++*column)
        at += piece_add(&piece, COLOR_TITLE, text + at, size - at);
    piece_show(&piece, COLOR_TITLE);
}

static void show_status(const Editor *e)
{
    unsigned column = 0;
    char place[48];

    if (e->mode == EDITOR_ASKING) {
        add_to_status(e, &column, "Leave without saving? y or n");
    } else if (e->message[0]) {
        add_to_status(e, &column, e->message);
    } else {
        snprintf(place, sizeof place, "%s %u:%u of %u", e->changed ? " *" : "", e->line,
                 e->column + 1, e->lines);
        add_to_status(e, &column, e->name);
        add_to_status(e, &column, place);
        add_to_status(e, &column,
                      "  Ctrl-S save, Ctrl-Q leave, Ctrl-F search, Ctrl-K cut, Ctrl-U paste");
    }
}

void editor_show(Editor *e)
{
    show_text(e);
    view_move(0, page(e));
    if (e->mode == EDITOR_SEARCHING) { /* it places the cursor too */
        line_show(&e->search, COLOR_TITLE, "Search: ");
        return;
    }
    view_restart_line();
    show_status(e);
    view_move(e->column - e->left, e->line - e->top_line);
}

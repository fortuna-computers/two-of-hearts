/* The terminal's core, around libvterm, which understands the codes and keeps the text. Here it becomes the cells that
 * are shown: those that changed are read from libvterm only when somebody asks for them. They are a view, which may begin
 * in the lines that left the screen, those of the history. */
#include "terminal.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "inside.h"
#include "utilities/utf8.h"

enum { INK = 7, PAPER = 0 }; /* when the program chose none */
enum { BRIGHT = 8 };         /* from a color of 0 to 7 to its bright one */

/* ---- libvterm's memory ---- */

/* libvterm doesn't check whether it got memory. So what fails while it is created goes back with longjmp, and what a
 * new size needs is taken before, while failing still changes nothing. */

typedef union Piece Piece;
union Piece {
    struct {
        Piece *previous, *next;
        size_t size;
    };
    max_align_t aligned;
};

enum { PREPARED = 6 }; /* what a new size needs: see prepare() */

/* A cell inside libvterm, which doesn't say its size. Too small a number only means that memory may end too late. */
enum { VTERM_CELL = 16 };

typedef struct {
    Piece *pieces; /* all that libvterm has */
    Piece *prepared[PREPARED];
    jmp_buf *creating; /* where to go without memory, or NULL */
} Memory;

static Piece *new_piece(size_t size)
{
    Piece *piece = malloc(sizeof *piece + size);

    if (piece)
        piece->size = size;
    return piece;
}

/* The smallest one that is enough, or NULL. */
static Piece *take_prepared(Memory *memory, size_t size)
{
    Piece **best = NULL;

    for (int i = 0; i < PREPARED; i++) {
        Piece **p = &memory->prepared[i];

        if (*p && (*p)->size >= size && (!best || (*p)->size < (*best)->size))
            best = p;
    }
    if (!best)
        return NULL;

    Piece *piece = *best;

    *best = NULL;
    return piece;
}

static void *vterm_gets(size_t size, void *data)
{
    Memory *memory = data;
    Piece *piece = take_prepared(memory, size);

    if (!piece)
        piece = new_piece(size);
    if (!piece) {
        if (memory->creating)
            longjmp(*memory->creating, 1);
        fprintf(stderr, "terminal: no memory for %zu bytes of libvterm\n", size);
        abort();
    }
    piece->previous = NULL;
    piece->next = memory->pieces;
    if (piece->next)
        piece->next->previous = piece;
    memory->pieces = piece;
    return memset(piece + 1, 0, size);
}

static void vterm_gives_back(void *what, void *data)
{
    Memory *memory = data;

    if (!what)
        return;

    Piece *piece = (Piece *)what - 1;

    if (piece->previous)
        piece->previous->next = piece->next;
    else
        memory->pieces = piece->next;
    if (piece->next)
        piece->next->previous = piece->previous;
    free(piece);
}

static void forget_prepared(Memory *memory)
{
    for (int i = 0; i < PREPARED; i++) {
        free(memory->prepared[i]);
        memory->prepared[i] = NULL;
    }
}

/* For vterm_set_size: the cells and the lines of the two screens, one line more and the tabs. */
static bool prepare(Memory *memory, int columns, int rows)
{
    size_t cells = (size_t)columns * (size_t)rows * VTERM_CELL, lines = (size_t)rows * sizeof(VTermLineInfo);
    const size_t sizes[PREPARED] = {
        cells, cells, lines, lines, (size_t)columns * sizeof(VTermScreenCell), ((size_t)columns + 7) / 8,
    };

    for (int i = 0; i < PREPARED; i++)
        if (!(memory->prepared[i] = new_piece(sizes[i]))) {
            forget_prepared(memory);
            return false;
        }
    return true;
}

static void free_all(Memory *memory)
{
    for (Piece *piece = memory->pieces, *next; piece; piece = next) {
        next = piece->next;
        free(piece);
    }
    memory->pieces = NULL;
}

static const VTermAllocatorFunctions allocator = { .malloc = vterm_gets, .free = vterm_gives_back };

/* ---- What libvterm tells ---- */

struct Terminal {
    int columns, rows;
    TerminalSend *send;
    void *data;
    Memory memory;
    VTerm *vterm;
    VTermScreen *screen;
    bool cursor_visible;
    bool other_screen; /* it shows, not the main one */
    bool typing;       /* in terminal_key */
    History history;
    int back;            /* how many lines of the history are in view, or above it: 0 to history.count */
    TerminalCell *cells; /* the view */
    VTermRect unread; /* in the view: the cells that changed since they were read; empty if start_row == end_row */
    int first_changed, last_changed; /* for terminal_changed; none if first > last */
    char text[1000]; /* on its way to libvterm */
    size_t text_size;
    char begun[4]; /* a character whose other bytes didn't come yet */
    size_t begun_size;
};

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

static int larger(int a, int b)
{
    return a > b ? a : b;
}

/* This part of the view has to be read again. It may go beyond the end. */
static void view_changed(Terminal *t, VTermRect rect)
{
    VTermRect *u = &t->unread;

    rect.end_row = smaller(rect.end_row, t->rows);
    if (rect.start_row >= rect.end_row || rect.start_col >= rect.end_col)
        return;
    if (u->start_row == u->end_row)
        *u = rect;
    else
        *u = (VTermRect){
            .start_row = smaller(u->start_row, rect.start_row),
            .end_row = larger(u->end_row, rect.end_row),
            .start_col = smaller(u->start_col, rect.start_col),
            .end_col = larger(u->end_col, rect.end_col),
        };
    t->first_changed = smaller(t->first_changed, rect.start_row);
    t->last_changed = larger(t->last_changed, rect.end_row - 1);
}

static void view_changed_from(Terminal *t, int row)
{
    view_changed(t, (VTermRect){ .start_row = row, .end_row = t->rows, .start_col = 0, .end_col = t->columns });
}

static void look_from(Terminal *t, int back)
{
    if (back == t->back)
        return;
    t->back = back;
    view_changed_from(t, 0);
}

static int on_damage(VTermRect rect, void *data)
{
    Terminal *t = data;

    /* It may go beyond the screen, as when more lines are erased than there are. */
    rect.start_row = larger(rect.start_row, 0) + t->back;
    rect.end_row += t->back;
    rect.start_col = larger(rect.start_col, 0);
    view_changed(t, rect);
    return 1;
}

static int on_property(VTermProp property, VTermValue *value, void *data)
{
    Terminal *t = data;

    if (property == VTERM_PROP_CURSORVISIBLE)
        t->cursor_visible = value->boolean;
    if (property == VTERM_PROP_ALTSCREEN) {
        t->other_screen = value->boolean;
        look_from(t, 0);
    }
    return 1; /* the title, the shape of the cursor and the others show nothing */
}

static void on_output(const char *bytes, size_t size, void *data)
{
    Terminal *t = data;

    if (t->typing)
        look_from(t, 0);
    t->send(t->data, bytes, size);
}

/* ---- Cells ---- */

static uint8_t number_of(const VTermColor *color)
{
    if (VTERM_COLOR_IS_DEFAULT_FG(color))
        return INK;
    if (VTERM_COLOR_IS_DEFAULT_BG(color))
        return PAPER;
    if (VTERM_COLOR_IS_INDEXED(color))
        return color->indexed.idx;
    return colors_nearest(color->rgb.red, color->rgb.green, color->rgb.blue);
}

static TerminalCell cell_of(const VTermScreenCell *from)
{
    TerminalCell cell = { .character = from->chars[0], .ink = number_of(&from->fg), .paper = number_of(&from->bg) };

    if (cell.character == 0 || cell.character == (uint32_t)-1 || from->attrs.conceal)
        cell.character = ' ';
    if (from->attrs.bold) {
        cell.marks |= TERMINAL_BOLD;
        if (cell.ink < BRIGHT)
            cell.ink += BRIGHT;
    }
    if (from->attrs.underline)
        cell.marks |= TERMINAL_UNDERLINE;
    if (from->attrs.italic)
        cell.marks |= TERMINAL_ITALIC;
    if (from->attrs.strike)
        cell.marks |= TERMINAL_STRIKE;
    if (from->attrs.blink)
        cell.marks |= TERMINAL_BLINK;
    if (from->attrs.reverse) { /* also that of the whole screen */
        uint8_t ink = cell.ink;

        cell.ink = cell.paper;
        cell.paper = ink;
    }
    return cell;
}

static bool is_second_half(const VTermScreenCell *cell)
{
    return cell->chars[0] == (uint32_t)-1;
}

/* Of libvterm's screen. */
static void read_row(Terminal *t, int row, TerminalCell *cells, int from, int end)
{
    for (int column = from; column < end; column++) {
        VTermScreenCell c;

        vterm_screen_get_cell(t->screen, (VTermPos){ .row = row, .col = column }, &c);
        cells[column] = cell_of(&c);
        /* The second half of a wide character still has the colors of what was there before. */
        if (is_second_half(&c) && column > 0) {
            cells[column] = cells[column - 1];
            cells[column].character = ' ';
        }
    }
}

static void read_old_row(const HistoryLine *line, TerminalCell *cells, int from, int end)
{
    for (int column = from; column < end; column++) {
        cells[column] = (TerminalCell){ .character = ' ', .ink = INK, .paper = PAPER };
        if (column >= line->columns)
            continue;

        HistoryCell c = line->cells[column];

        cells[column] = (TerminalCell){ .character = c.character ? c.character : ' ', .ink = c.ink, .paper = c.paper };
    }
}

/* Brings cells, and what changed, up to date. */
static void read_changes(Terminal *t)
{
    vterm_screen_flush_damage(t->screen);

    /* One column more, which may be the second half of a wide character. */
    int end = smaller(t->unread.end_col + 1, t->columns);

    for (int row = t->unread.start_row; row < t->unread.end_row; row++) {
        TerminalCell *cells = t->cells + (size_t)row * (size_t)t->columns;

        if (row < t->back)
            read_old_row(history_line(&t->history, t->history.count - t->back + row), cells, t->unread.start_col, end);
        else
            read_row(t, row - t->back, cells, t->unread.start_col, end);
    }
    t->unread = (VTermRect){ 0 };
}

/* ---- The history ---- */

static bool shows_nothing(const VTermScreenCell *cell)
{
    return cell->chars[0] == 0 && VTERM_COLOR_IS_DEFAULT_BG(&cell->bg) && !cell->attrs.reverse &&
           !cell->attrs.underline && !cell->attrs.strike;
}

/* A line leaves the top of the screen. */
static int on_line_out(int columns, const VTermScreenCell *cells, void *data)
{
    Terminal *t = data;

    /* Only when the size changes, and then libvterm gives those of the wrong screen. */
    if (t->other_screen)
        return 1;

    /* Most lines are short, and what isn't kept is empty: that saves time and memory. */
    while (columns > 0 && shows_nothing(&cells[columns - 1]))
        columns--;

    HistoryLine *line = history_add(&t->history, columns);

    for (int i = 0; line && i < columns; i++) {
        TerminalCell cell = cell_of(&cells[i]);

        line->cells[i] = (HistoryCell){
            .character = cell.character <= 0xFFFF ? (uint16_t)cell.character : '?',
            .ink = cell.ink,
            .paper = cell.paper,
        };
        if (i > 0 && is_second_half(&cells[i])) {
            line->cells[i] = line->cells[i - 1];
            line->cells[i].character = 0;
        }
    }
    if (t->back > 0) { /* the view stays with its lines, while they exist */
        int wanted = t->back + (line ? 1 : 0);

        t->back = smaller(wanted, t->history.count);
        view_changed_from(t, t->back < wanted ? 0 : t->back - 1);
    }
    return 1;
}

/* The screen grew, and takes the newest line back. 0: there is none. */
static int on_line_back(int columns, VTermScreenCell *cells, void *data)
{
    Terminal *t = data;

    if (t->history.count == 0)
        return 0;

    const HistoryLine *line = history_line(&t->history, t->history.count - 1);

    for (int i = 0; i < columns; i++) {
        HistoryCell from = { .character = ' ', .ink = INK, .paper = PAPER };

        if (i < line->columns)
            from = line->cells[i];

        bool wide = i + 1 < columns && i + 1 < line->columns && line->cells[i + 1].character == 0;

        cells[i] = (VTermScreenCell){ .chars = { from.character ? from.character : ' ' }, .width = wide ? 2 : 1 };
        vterm_color_indexed(&cells[i].fg, from.ink);
        vterm_color_indexed(&cells[i].bg, from.paper);
    }
    history_remove_newest(&t->history);
    return 1;
}

static int on_clear_history(void *data)
{
    Terminal *t = data;

    history_clear(&t->history);
    look_from(t, 0);
    return 1;
}

static const VTermScreenCallbacks callbacks = {
    .damage = on_damage,
    .settermprop = on_property,
    .sb_pushline = on_line_out,
    .sb_popline = on_line_back,
    .sb_clear = on_clear_history,
};

/* ---- Text on its way to libvterm ---- */

/* libvterm gets only whole characters of good UTF-8, and U+FFFD in place of what isn't. By itself it loses a character
 * that is cut between two calls. And it writes outside of its memory with U+0080 to U+009F, old control characters
 * without a width, which take the cursor to the left of the screen, and with over 1,023 characters at once that end in
 * wrong UTF-8. */

static void give_text(Terminal *t)
{
    vterm_input_write(t->vterm, t->text, t->text_size);
    t->text_size = 0;
}

static void add_text(Terminal *t, const char *bytes, size_t size)
{
    if (size > sizeof t->text - t->text_size)
        give_text(t);
    memcpy(t->text + t->text_size, bytes, size);
    t->text_size += size;
}

static void add_wrong(Terminal *t)
{
    add_text(t, "\xEF\xBF\xBD", 3); /* U+FFFD */
}

static void end_character(Terminal *t)
{
    uint32_t character;
    size_t size = t->begun_size;

    t->begun_size = 0;
    if (utf8_decode(t->begun, size, &character) != size || character == UTF8_INVALID ||
        (character >= 0x80 && character <= 0x9F))
        add_wrong(t);
    else
        add_text(t, t->begun, size);
}

static void put_byte(Terminal *t, char byte)
{
    bool goes_on = ((unsigned char)byte & 0xC0) == 0x80;

    if (t->begun_size > 0 && !goes_on) {
        t->begun_size = 0;
        add_wrong(t);
    }
    if (t->begun_size == 0) {
        size_t length = utf8_size((unsigned char)byte);

        if (length == 1)
            add_text(t, &byte, 1);
        else if (length == 0)
            add_wrong(t);
        else
            t->begun[t->begun_size++] = byte;
        return;
    }
    t->begun[t->begun_size++] = byte;
    if (t->begun_size == utf8_size((unsigned char)t->begun[0]))
        end_character(t);
}

/* ---- The interface ---- */

static bool size_is_good(int columns, int rows)
{
    return columns >= 1 && columns <= TERMINAL_MAX && rows >= 1 && rows <= TERMINAL_MAX;
}

/* libvterm's columns. With only one, it would write a wide character outside of the screen: it has two, and the second
 * isn't shown. */
static int columns_inside(int columns)
{
    return larger(columns, 2);
}

static TerminalCell *new_cells(int columns, int rows)
{
    return malloc((size_t)columns * (size_t)rows * sizeof(TerminalCell));
}

/* false: no memory. */
static bool start_vterm(Terminal *t)
{
    jmp_buf no_memory;

    t->memory.creating = &no_memory;
    if (setjmp(no_memory)) {
        free_all(&t->memory);
        return false;
    }
    t->vterm = vterm_build(&(struct VTermBuilder){
        .rows = t->rows,
        .cols = columns_inside(t->columns),
        .allocator = &allocator,
        .allocdata = &t->memory,
    });
    vterm_set_utf8(t->vterm, 1);
    vterm_output_set_callback(t->vterm, on_output, t);
    t->screen = vterm_obtain_screen(t->vterm);
    vterm_screen_set_callbacks(t->screen, &callbacks, t);
    vterm_screen_set_damage_merge(t->screen, VTERM_DAMAGE_SCROLL);
    vterm_screen_enable_altscreen(t->screen, 1);
    vterm_screen_reset(t->screen, 1);
    t->memory.creating = NULL;
    return true;
}

Error terminal_create(int columns, int rows, TerminalSend *send, void *data, Terminal **terminal)
{
    *terminal = NULL;
    if (!size_is_good(columns, rows))
        return ERROR_BAD_REQUEST;

    Terminal *t = calloc(1, sizeof *t);

    if (!t)
        return ERROR_NO_MEMORY;
    t->columns = columns;
    t->rows = rows;
    t->send = send;
    t->data = data;
    t->first_changed = rows;
    t->last_changed = -1;
    t->cells = new_cells(columns, rows);
    if (!t->cells || !start_vterm(t)) {
        free(t->cells);
        free(t);
        return ERROR_NO_MEMORY;
    }
    *terminal = t;
    return OK;
}

void terminal_close(Terminal *terminal)
{
    if (!terminal)
        return;
    vterm_free(terminal->vterm);
    history_clear(&terminal->history);
    free(terminal->cells);
    free(terminal);
}

Error terminal_resize(Terminal *terminal, int columns, int rows)
{
    Terminal *t = terminal;

    if (!size_is_good(columns, rows))
        return ERROR_BAD_REQUEST;
    if (columns == t->columns && rows == t->rows)
        return OK;

    TerminalCell *cells = new_cells(columns, rows);

    if (!cells || !prepare(&t->memory, columns_inside(columns), rows)) {
        free(cells);
        return ERROR_NO_MEMORY;
    }
    /* What is pending has the old size. */
    vterm_screen_flush_damage(t->screen);
    t->unread = (VTermRect){ 0 };
    t->back = 0;
    t->first_changed = rows;
    t->last_changed = -1;
    free(t->cells);
    t->cells = cells;
    t->columns = columns;
    t->rows = rows;
    vterm_set_size(t->vterm, rows, columns_inside(columns)); /* it reports all of them as changed */
    resized_repair(t->vterm);
    forget_prepared(&t->memory);
    return OK;
}

void terminal_write(Terminal *terminal, const char *text, size_t size)
{
    for (size_t i = 0; i < size; i++)
        put_byte(terminal, text[i]);
    give_text(terminal);
}

void terminal_key(Terminal *terminal, const B2hKeyEvent *event)
{
    terminal->typing = true;
    keys_send(terminal->vterm, event);
    terminal->typing = false;
}

static int within(int value, int count)
{
    return larger(0, smaller(value, count - 1));
}

bool terminal_mouse(Terminal *terminal, const TerminalMouse *event)
{
    Terminal *t = terminal;

    /* The program knows nothing of the history: above its first row, the pointer is on it. */
    return mouse_send(t->vterm, within(event->column, t->columns), within(event->row - t->back, t->rows), event);
}

void terminal_look_back(Terminal *terminal, int lines)
{
    Terminal *t = terminal;

    if (t->other_screen)
        return;
    if (lines == 0 || lines < -t->back)
        look_from(t, 0);
    else
        look_from(t, lines > t->history.count - t->back ? t->history.count : t->back + lines);
}

const TerminalCell *terminal_cells(Terminal *terminal)
{
    read_changes(terminal);
    return terminal->cells;
}

void terminal_cursor(Terminal *terminal, TerminalCursor *cursor)
{
    VTermPos at;

    vterm_state_get_cursorpos(vterm_obtain_state(terminal->vterm), &at);

    int row = at.row + terminal->back;

    *cursor = (TerminalCursor){
        .column = smaller(at.col, terminal->columns - 1),
        .row = smaller(row, terminal->rows - 1),
        .visible = terminal->cursor_visible && row < terminal->rows,
    };
}

bool terminal_changed(Terminal *terminal, int *first_row, int *last_row)
{
    vterm_screen_flush_damage(terminal->screen);
    if (terminal->first_changed > terminal->last_changed)
        return false;
    *first_row = terminal->first_changed;
    *last_row = terminal->last_changed;
    terminal->first_changed = terminal->rows;
    terminal->last_changed = -1;
    return true;
}

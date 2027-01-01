/* The terminal's core, library/terminal/, alone: with the PC's own C library, GCC's checks of memory, and no kernel. A
 * shorter one runs in a program, also on the board: test/programs/terminal-core.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "terminal/terminal.h"

static int failures;

static void check(bool good, int line, const char *what)
{
    if (good)
        return;
    failures++;
    printf("terminal.c:%d: %s\n", line, what);
}
#define CHECK(condition) check((condition), __LINE__, #condition)

/* ---- No memory ---- */

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);

static int mallocs_left = -1; /* before one fails; -1: none does */

static int mallocs_to_fail;   /* before the others work */

static bool has_memory(void)
{
    if (mallocs_to_fail > 0) {
        mallocs_to_fail--;
        return false;
    }
    return mallocs_left < 0 || mallocs_left-- > 0;
}

void *__wrap_malloc(size_t size)
{
    return has_memory() ? __real_malloc(size) : NULL;
}

void *__wrap_calloc(size_t count, size_t size)
{
    return has_memory() ? __real_calloc(count, size) : NULL;
}

/* ---- Helpers ---- */

static char sent[4096];
static size_t sent_size;

static void on_send(void *data, const char *bytes, size_t size)
{
    CHECK(data == sent);
    if (size > sizeof sent - sent_size)
        sent_size = 0; /* random bytes ask much, and nobody looks at the answers */
    memcpy(sent + sent_size, bytes, size);
    sent_size += size;
}

static Terminal *create(int columns, int rows)
{
    Terminal *t;

    sent_size = 0;
    if (terminal_create(columns, rows, on_send, sent, &t) != OK) {
        printf("no terminal of %dx%d\n", columns, rows);
        exit(1);
    }
    return t;
}

static void put(Terminal *t, const char *text)
{
    terminal_write(t, text, strlen(text));
}

static bool was_sent(const char *bytes, size_t size)
{
    bool same = sent_size == size && memcmp(sent, bytes, size) == 0;

    if (!same) {
        printf("sent:");
        for (size_t i = 0; i < sent_size; i++)
            printf(" %02x", (unsigned char)sent[i]);
        printf("\n");
    }
    sent_size = 0;
    return same;
}
#define SENT(text) was_sent(text, sizeof text - 1)

/* The row has this text in ASCII, and then only spaces. */
static bool row_is(Terminal *t, int columns, int row, const char *text)
{
    const TerminalCell *cells = terminal_cells(t) + row * columns;

    for (int i = 0; i < columns; i++)
        if (cells[i].character != (*text ? (unsigned char)*text++ : ' '))
            return false;
    return *text == '\0';
}

static bool cursor_is(Terminal *t, int column, int row)
{
    TerminalCursor c;

    terminal_cursor(t, &c);
    return c.column == column && c.row == row;
}

static bool cell_is(Terminal *t, int at, uint32_t character, int ink, int paper, int marks)
{
    TerminalCell c = terminal_cells(t)[at];

    if (c.character == character && c.ink == ink && c.paper == paper && c.marks == marks)
        return true;
    printf("cell %d: U+%04X, ink %d, paper %d, marks %d\n", at, (unsigned)c.character, c.ink, c.paper, c.marks);
    return false;
}

static bool same_cells(Terminal *a, Terminal *b, int count)
{
    const TerminalCell *x = terminal_cells(a), *y = terminal_cells(b);

    for (int i = 0; i < count; i++)
        if (x[i].character != y[i].character || x[i].ink != y[i].ink || x[i].paper != y[i].paper ||
            x[i].marks != y[i].marks)
            return false;
    return true;
}

static uint32_t random_state = 7301;

static uint32_t random_number(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

/* ---- Text ---- */

static void test_text(void)
{
    Terminal *t = create(10, 4);

    CHECK(row_is(t, 10, 0, "") && row_is(t, 10, 3, ""));
    CHECK(cell_is(t, 0, ' ', 7, 0, 0));
    CHECK(cursor_is(t, 0, 0));
    put(t, "hello\r\nworld");
    CHECK(row_is(t, 10, 0, "hello") && row_is(t, 10, 1, "world"));
    CHECK(cursor_is(t, 5, 1));

    /* The last column: the next character wraps, not the cursor. */
    put(t, "\x1b[2J\x1b[H0123456789");
    CHECK(cursor_is(t, 9, 0));
    put(t, "ab");
    CHECK(row_is(t, 10, 0, "0123456789") && row_is(t, 10, 1, "ab"));

    /* Scrolling, of all and of a region. */
    put(t, "\x1b[2J\x1b[H1\r\n2\r\n3\r\n4\r\n5");
    CHECK(row_is(t, 10, 0, "2") && row_is(t, 10, 3, "5"));
    put(t, "\x1b[2;3r\x1b[3;1Hx\r\ny\x1b[r");
    CHECK(row_is(t, 10, 0, "2") && row_is(t, 10, 1, "x") && row_is(t, 10, 2, "y") && row_is(t, 10, 3, "5"));
    put(t, "\x1b[2;3r\x1b[2;1H\x1bMz\x1b[r");
    CHECK(row_is(t, 10, 0, "2") && row_is(t, 10, 1, "z") && row_is(t, 10, 2, "x") && row_is(t, 10, 3, "5"));

    /* Clearing. */
    put(t, "\x1b[1;1Habcdef\x1b[1;4H\x1b[K");
    CHECK(row_is(t, 10, 0, "abc"));
    put(t, "\x1b[1K");
    CHECK(row_is(t, 10, 0, ""));
    put(t, "\x1b[2;1H\x1b[J");
    CHECK(row_is(t, 10, 1, "") && row_is(t, 10, 3, ""));

    /* The other screen, and back. */
    put(t, "\x1b[2J\x1b[Hfirst\x1b[?1049h");
    CHECK(row_is(t, 10, 0, ""));
    put(t, "\x1b[Hsecond");
    CHECK(row_is(t, 10, 0, "second"));
    put(t, "\x1b[?1049l");
    CHECK(row_is(t, 10, 0, "first") && cursor_is(t, 5, 0));

    /* The cursor can be hidden. */
    TerminalCursor c;

    terminal_cursor(t, &c);
    CHECK(c.visible);
    put(t, "\x1b[?25l");
    terminal_cursor(t, &c);
    CHECK(!c.visible);
    put(t, "\x1b[?25h");
    terminal_cursor(t, &c);
    CHECK(c.visible);

    /* What shows nothing. */
    put(t, "\x1b[2J\x1b[H\a\x1b]0;title\a\x1b]2;title\x1b\\\x1b[5 q\x1b[?9999h\x1b[1;2;3y\x1bP1$rx\x1b\\ok");
    CHECK(row_is(t, 10, 0, "ok"));
    CHECK(sent_size == 0);

    /* Questions. */
    put(t, "\x1b[6n");
    CHECK(SENT("\x1b[1;3R"));
    put(t, "\x1b[c");
    CHECK(SENT("\x1b[?1;2c"));
    terminal_close(t);
    terminal_close(NULL);
}

static void test_characters(void)
{
    Terminal *t = create(10, 3);

    put(t, "\xc3\xa7\xe2\x82\xac\xf0\x9f\x98\x80x"); /* ç € and a wide face */
    CHECK(cell_is(t, 0, 0xE7, 7, 0, 0) && cell_is(t, 1, 0x20AC, 7, 0, 0));
    CHECK(cell_is(t, 2, 0x1F600, 7, 0, 0) && cell_is(t, 3, ' ', 7, 0, 0) && cell_is(t, 4, 'x', 7, 0, 0));

    /* Both cells of a wide one have its colors. */
    put(t, "\x1b[2J\x1b[H\x1b[31mab\x1b[H\x1b[44;4m\xe4\xb8\xad");
    CHECK(cell_is(t, 0, 0x4E2D, 1, 4, TERMINAL_UNDERLINE) && cell_is(t, 1, ' ', 1, 4, TERMINAL_UNDERLINE));
    terminal_cells(t);
    put(t, "\x1b[0m\x1b[HA"); /* over its first half */
    CHECK(cell_is(t, 0, 'A', 7, 0, 0) && cell_is(t, 1, ' ', 7, 0, 0));

    /* One that doesn't fit in the line goes to the next. */
    put(t, "\x1b[2J\x1b[H123456789\xe4\xb8\xad");
    CHECK(row_is(t, 10, 0, "123456789") && cell_is(t, 10, 0x4E2D, 7, 0, 0));

    /* An accent of its own is lost. */
    put(t, "\x1b[2J\x1b[He\xcc\x81x");
    CHECK(row_is(t, 10, 0, "ex"));

    /* Wrong UTF-8: a byte alone, one too many, a long zero, half of a pair, beyond the last. */
    static const char *const wrong[] = { "\xff", "\xc3", "\xe2\x82", "\xc0\x80", "\xed\xa0\x80", "\xf0\x9f",
                                         "\xf7\xbf\xbf\xbf" };

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        char text[32];

        snprintf(text, sizeof text, "\x1b[2J\x1b[H%sz", wrong[i]);
        put(t, text);

        int wide = 1; /* each byte that begins nothing is one */

        while (wide < 4 && terminal_cells(t)[wide].character == 0xFFFD)
            wide++;
        CHECK(cell_is(t, 0, 0xFFFD, 7, 0, 0) && cell_is(t, wide, 'z', 7, 0, 0));
    }
    /* The old control characters, and what looks like one once another is taken out. */
    put(t, "\x1b[2J\x1b[H\xc2\x81z\xc2\x9b\xc2\xa0\xc2\xc2\x81\x81");
    CHECK(cell_is(t, 0, 0xFFFD, 7, 0, 0) && cell_is(t, 1, 'z', 7, 0, 0) && cell_is(t, 2, 0xFFFD, 7, 0, 0));
    CHECK(cell_is(t, 3, 0xA0, 7, 0, 0) && cell_is(t, 4, 0xFFFD, 7, 0, 0));
    put(t, "\x1b[2J\x1b[H\xc2\r\x83"); /* with a code between its two bytes */
    CHECK(cursor_is(t, 1, 0));
    put(t, "\x1b[2J\x1b[H\xc2");
    put(t, "\x81z");
    CHECK(cell_is(t, 0, 0xFFFD, 7, 0, 0) && cell_is(t, 1, 'z', 7, 0, 0) && cursor_is(t, 2, 0));
    put(t, "\xe2");
    terminal_close(t);

    /* At the end of what libvterm's buffer takes, and beyond. */
    for (int size = 990; size < 1030; size++) {
        char text[1100];

        memset(text, 'a', sizeof text);
        memcpy(text + size, "\xc3z\xc3z", 4);
        t = create(200, 7);
        terminal_write(t, text, (size_t)size + 4);
        CHECK(cell_is(t, size, 0xFFFD, 7, 0, 0) && cell_is(t, size + 1, 'z', 7, 0, 0));
        CHECK(cell_is(t, size + 2, 0xFFFD, 7, 0, 0) && cell_is(t, size + 3, 'z', 7, 0, 0));
        terminal_close(t);
    }
}

/* ---- Each code split at every byte ---- */

static void test_split(void)
{
    static const char *const texts[] = {
        "ab\x1b[1;31;44mcd\x1b[0m\r\nef",
        "\x1b[38;5;208mx\x1b[48;2;10;200;30my\x1b[38:2::1:2:3mz",
        "begin \xc3\xa7\xe2\x82\xac\xf0\x9f\x98\x80\xe4\xb8\xad", /* not at the start: libvterm loses those cut */
        "1\r\n2\r\n3\r\n4\r\n5\x1b[2;3r\x1b[3;1H\n\n\x1b[r",
        "one\x1b[?1049htwo\x1b[?1049lthree",
        "\x1b]0;a title\x1b\\text\x1b]2;b\a\x1b[3Dmore\x1b[6n",
        "\x1b(0lqk\x1b(B\x1b[?5h\x1b[10;10Hq\x1b[2@\x1b[P\x1b[L\x1b[M",
        "\xe2\x82q\xffw\xc2\r\x83\xf0\x9f\x1b[999;999H!\x1b[?25l",
    };

    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        size_t size = strlen(texts[i]);
        Terminal *whole = create(20, 4);
        TerminalCursor wanted, got;
        char answer[64];

        put(whole, texts[i]);
        terminal_cursor(whole, &wanted);

        size_t answer_size = sent_size;

        memcpy(answer, sent, answer_size);
        for (size_t at = 0; at <= size; at++) { /* at size: every byte alone */
            Terminal *parts = create(20, 4);

            if (at < size) {
                terminal_write(parts, texts[i], at);
                terminal_cells(parts);
                terminal_write(parts, texts[i] + at, size - at);
            } else {
                for (size_t j = 0; j < size; j++)
                    terminal_write(parts, texts[i] + j, 1);
            }
            terminal_cursor(parts, &got);
            CHECK(same_cells(whole, parts, 20 * 4));
            CHECK(got.column == wanted.column && got.row == wanted.row && got.visible == wanted.visible);
            CHECK(was_sent(answer, answer_size));
            terminal_close(parts);
        }
        terminal_close(whole);
    }
}

/* ---- Random bytes ---- */

static bool all_good(Terminal *t, int columns, int rows)
{
    const TerminalCell *cells = terminal_cells(t);
    TerminalCursor c;

    for (int i = 0; i < columns * rows; i++)
        if (cells[i].character < ' ' || cells[i].character > 0x10FFFF) {
            printf("in %dx%d, cell %d: %X\n", columns, rows, i, (unsigned)cells[i].character);
            return false;
        }
    terminal_cursor(t, &c);
    if (c.column >= 0 && c.column < columns && c.row >= 0 && c.row < rows)
        return true;
    printf("in %dx%d, the cursor: %d, %d\n", columns, rows, c.column, c.row);
    return false;
}

/* Bytes of any kind, or mostly what codes are made of. */
static char random_byte(bool codes)
{
    static const char common[] = "\x1b\x1b\x1b[[[[???;;;0123456789hlmrHJKLMPS@XABCDn# ab\n\n\r\t\b\xe4\xb8\xad()06378=>c$'\"";

    return codes ? common[random_number() % (sizeof common - 1)] : (char)random_number();
}

/* Two terminals get the same: one is looked at all the time, the other at the end. */
static void send_random(int columns, int rows, bool codes, bool resizing)
{
    enum { SIZE = 100 * 1024 };
    static char bytes[SIZE];
    Terminal *often = create(columns, rows), *once = create(columns, rows);

    for (int i = 0; i < SIZE; i++)
        bytes[i] = random_byte(codes);
    for (int at = 0, size; at < SIZE; at += size) {
        int first, last;

        size = 1 + (int)(random_number() % (random_number() % 8 == 0 ? 5000 : 300));
        if (size > SIZE - at)
            size = SIZE - at;
        terminal_write(often, bytes + at, (size_t)size);
        terminal_write(once, bytes + at, (size_t)size);
        if (random_number() % 4 == 0) {
            int lines = (int)(random_number() % 40) - 15;
            TerminalMouse event = {
                .column = (int)(random_number() % 200) - 30,
                .row = (int)(random_number() % 60) - 10,
                .button = (int)(random_number() % 8),
                .pressed = random_number() % 2,
                .wheel = (int)(random_number() % 3) - 1,
            };

            terminal_look_back(often, lines);
            terminal_look_back(once, lines);
            terminal_mouse(often, &event);
            terminal_mouse(once, &event);
        }
        if (!all_good(often, columns, rows)) {
            CHECK(!"a wrong cell or cursor");
            break;
        }
        if (terminal_changed(often, &first, &last))
            CHECK(first >= 0 && first <= last && last < rows);
        if (resizing && random_number() % 4 == 0) {
            columns = 1 + (int)(random_number() % 40);
            rows = 1 + (int)(random_number() % 12);
            CHECK(terminal_resize(often, columns, rows) == OK && terminal_resize(once, columns, rows) == OK);
        }
    }
    CHECK(same_cells(often, once, columns * rows));
    terminal_close(often);
    terminal_close(once);
}

static void test_random(void)
{
    static const int sizes[][2] = { { 1, 1 }, { 2, 2 }, { 3, 1 }, { 1, 5 }, { 20, 5 }, { 135, 36 } };

    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++)
        for (int codes = 0; codes < 2; codes++)
            send_random(sizes[i][0], sizes[i][1], codes, false);
    for (int i = 0; i < 6; i++)
        send_random(20, 5, i % 3 != 0, true);
}

/* ---- Colors ---- */

static void test_colors(void)
{
    Terminal *t = create(40, 3);
    char text[64];

    for (int i = 0; i < 8; i++) {
        snprintf(text, sizeof text, "\x1b[H\x1b[0;%d;%dmx", 30 + i, 47 - i);
        put(t, text);
        CHECK(cell_is(t, 0, 'x', i, 7 - i, 0));
        snprintf(text, sizeof text, "\x1b[H\x1b[0;%d;%dmx", 90 + i, 107 - i);
        put(t, text);
        CHECK(cell_is(t, 0, 'x', 8 + i, 15 - i, 0));
        snprintf(text, sizeof text, "\x1b[H\x1b[0;1;%d;%dmx", 30 + i, 47 - i); /* only the ink gets bright */
        put(t, text);
        CHECK(cell_is(t, 0, 'x', 8 + i, 7 - i, TERMINAL_BOLD));
    }
    for (int i = 0; i < 256; i++) {
        snprintf(text, sizeof text, "\x1b[H\x1b[0;38;5;%d;48;5;%dmx", i, 255 - i);
        put(t, text);
        CHECK(cell_is(t, 0, 'x', i, 255 - i, 0));
    }

    /* Each color of the cube and each gray, in 24 bits, is itself; and some near ones. */
    static const int levels[] = { 0, 95, 135, 175, 215, 255 };

    for (int i = 0; i < 240; i++) {
        int gray = 8 + 10 * (i - 216);
        int r = i < 216 ? levels[i / 36] : gray, g = i < 216 ? levels[i / 6 % 6] : gray, b = i < 216 ? levels[i % 6] : gray;

        snprintf(text, sizeof text, "\x1b[H\x1b[0;38;2;%d;%d;%dmx", r, g, b);
        put(t, text);
        CHECK(cell_is(t, 0, 'x', 16 + i, 0, 0));
    }
    put(t, "\x1b[H\x1b[0;38;2;250;3;5;48;2;130;126;128mx");
    CHECK(cell_is(t, 0, 'x', 196, 244, 0));

    put(t, "\x1b[H\x1b[0;1mx"); /* bold without a color */
    CHECK(cell_is(t, 0, 'x', 15, 0, TERMINAL_BOLD));
    put(t, "\x1b[H\x1b[0;1;38;5;100mx");
    CHECK(cell_is(t, 0, 'x', 100, 0, TERMINAL_BOLD));
    put(t, "\x1b[H\x1b[0;3;4;5;9mx");
    CHECK(cell_is(t, 0, 'x', 7, 0, TERMINAL_ITALIC | TERMINAL_UNDERLINE | TERMINAL_BLINK | TERMINAL_STRIKE));
    put(t, "\x1b[H\x1b[0;8mx"); /* hidden */
    CHECK(cell_is(t, 0, ' ', 7, 0, 0));

    /* Reverse, of a character, of the screen, and both. */
    put(t, "\x1b[2J\x1b[H\x1b[0;7;32mx\x1b[0;32my");
    CHECK(cell_is(t, 0, 'x', 0, 2, 0) && cell_is(t, 1, 'y', 2, 0, 0) && cell_is(t, 80, ' ', 7, 0, 0));
    put(t, "\x1b[?5h");
    CHECK(cell_is(t, 0, 'x', 2, 0, 0) && cell_is(t, 1, 'y', 0, 2, 0) && cell_is(t, 80, ' ', 0, 7, 0));
    put(t, "\x1b[?5l");
    CHECK(cell_is(t, 0, 'x', 0, 2, 0) && cell_is(t, 1, 'y', 2, 0, 0) && cell_is(t, 80, ' ', 7, 0, 0));
    terminal_close(t);
}

/* ---- Keys ---- */

static void press_with(Terminal *t, int key, unsigned held, uint32_t character)
{
    sent_size = 0;
    terminal_key(t, &(B2hKeyEvent){ .key = key, .action = B2H_PRESSED, .held = held, .character = character });
}

static bool key_sends(Terminal *t, int key, unsigned held, uint32_t character, const char *wanted)
{
    press_with(t, key, held, character);
    return was_sent(wanted, strlen(wanted));
}
#define KEY(key, held, character, wanted) CHECK(key_sends(t, key, held, character, wanted))

static void test_names(Terminal *t, bool application)
{
    static const struct {
        int key;
        const char *normal, *application; /* NULL: the same */
    } names[] = {
        { B2H_KEY_ENTER, "\r", NULL },
        { B2H_KEY_ESCAPE, "\x1b", NULL },
        { B2H_KEY_BACKSPACE, "\x7f", NULL },
        { B2H_KEY_TAB, "\t", NULL },
        { B2H_KEY_SPACE, "", NULL }, /* its character is sent */
        { B2H_KEY_CAPS_LOCK, "", NULL },
        { B2H_KEY_SCROLL_LOCK, "", NULL },
        { B2H_KEY_NUM_LOCK, "", NULL },
        { B2H_KEY_F1, "\x1bOP", NULL },
        { B2H_KEY_F2, "\x1bOQ", NULL },
        { B2H_KEY_F3, "\x1bOR", NULL },
        { B2H_KEY_F4, "\x1bOS", NULL },
        { B2H_KEY_F5, "\x1b[15~", NULL },
        { B2H_KEY_F6, "\x1b[17~", NULL },
        { B2H_KEY_F7, "\x1b[18~", NULL },
        { B2H_KEY_F8, "\x1b[19~", NULL },
        { B2H_KEY_F9, "\x1b[20~", NULL },
        { B2H_KEY_F10, "\x1b[21~", NULL },
        { B2H_KEY_F11, "\x1b[23~", NULL },
        { B2H_KEY_F12, "\x1b[24~", NULL },
        { B2H_KEY_F13, "", NULL },
        { B2H_KEY_F14, "", NULL },
        { B2H_KEY_F15, "", NULL },
        { B2H_KEY_F16, "", NULL },
        { B2H_KEY_F17, "", NULL },
        { B2H_KEY_F18, "", NULL },
        { B2H_KEY_F19, "", NULL },
        { B2H_KEY_F20, "", NULL },
        { B2H_KEY_F21, "", NULL },
        { B2H_KEY_F22, "", NULL },
        { B2H_KEY_F23, "", NULL },
        { B2H_KEY_F24, "", NULL },
        { B2H_KEY_PRINT_SCREEN, "", NULL },
        { B2H_KEY_PAUSE, "", NULL },
        { B2H_KEY_INSERT, "\x1b[2~", NULL },
        { B2H_KEY_HOME, "\x1b[H", "\x1bOH" },
        { B2H_KEY_END, "\x1b[F", "\x1bOF" },
        { B2H_KEY_PAGE_UP, "\x1b[5~", NULL },
        { B2H_KEY_PAGE_DOWN, "\x1b[6~", NULL },
        { B2H_KEY_DELETE, "\x1b[3~", NULL },
        { B2H_KEY_LEFT, "\x1b[D", "\x1bOD" },
        { B2H_KEY_RIGHT, "\x1b[C", "\x1bOC" },
        { B2H_KEY_UP, "\x1b[A", "\x1bOA" },
        { B2H_KEY_DOWN, "\x1b[B", "\x1bOB" },
        { B2H_KEY_MENU, "", NULL },
        { B2H_KEY_LEFT_CTRL, "", NULL },
        { B2H_KEY_LEFT_SHIFT, "", NULL },
        { B2H_KEY_LEFT_ALT, "", NULL },
        { B2H_KEY_LEFT_WINDOWS, "", NULL },
        { B2H_KEY_RIGHT_CTRL, "", NULL },
        { B2H_KEY_RIGHT_SHIFT, "", NULL },
        { B2H_KEY_RIGHT_ALT, "", NULL },
        { B2H_KEY_RIGHT_WINDOWS, "", NULL },
        { B2H_KEY_PAD_0, "\x1b[2~", NULL }, /* the pad without characters */
        { B2H_KEY_PAD_1, "\x1b[F", "\x1bOF" },
        { B2H_KEY_PAD_2, "\x1b[B", "\x1bOB" },
        { B2H_KEY_PAD_3, "\x1b[6~", NULL },
        { B2H_KEY_PAD_4, "\x1b[D", "\x1bOD" },
        { B2H_KEY_PAD_5, "", NULL },
        { B2H_KEY_PAD_6, "\x1b[C", "\x1bOC" },
        { B2H_KEY_PAD_7, "\x1b[H", "\x1bOH" },
        { B2H_KEY_PAD_8, "\x1b[A", "\x1bOA" },
        { B2H_KEY_PAD_9, "\x1b[5~", NULL },
        { B2H_KEY_PAD_POINT, "\x1b[3~", NULL },
        { B2H_KEY_PAD_DIVIDE, "/", NULL },
        { B2H_KEY_PAD_MULTIPLY, "*", NULL },
        { B2H_KEY_PAD_MINUS, "-", NULL },
        { B2H_KEY_PAD_PLUS, "+", NULL },
        { B2H_KEY_PAD_ENTER, "\r", NULL },
        { B2H_KEY_PAD_EQUALS, "=", NULL },
        { B2H_KEY_PAD_COMMA, ",", NULL },
    };

    CHECK(sizeof names / sizeof names[0] == B2H_KEY_PAD_COMMA - B2H_KEY_ENTER + 1);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(names[i].key == B2H_KEY_ENTER + (int)i);
        KEY(names[i].key, 0, 0, application && names[i].application ? names[i].application : names[i].normal);
    }
}

static void test_keys(void)
{
    Terminal *t = create(10, 3);

    test_names(t, false);
    put(t, "\x1b[?1h");
    test_names(t, true);
    put(t, "\x1b[?1l");
    test_names(t, false);

    /* Characters. */
    KEY('A', 0, 'a', "a");
    KEY('A', B2H_SHIFT, 'A', "A");
    KEY(B2H_KEY_SPACE, 0, ' ', " ");
    KEY(B2H_KEY_SPACE, B2H_SHIFT, ' ', " ");
    KEY(0xC7, 0, 0xE7, "\xc3\xa7");
    KEY('5', 0, 0x20AC, "\xe2\x82\xac");
    KEY('5', 0, 0x1F600, "\xf0\x9f\x98\x80");
    KEY(B2H_KEY_SPACE, 0, '~', "~"); /* after a dead key */
    KEY('~', 0, 0, "");              /* the dead key itself */

    /* Ctrl and Alt: no character comes. */
    for (int i = 0; i < 26; i++) {
        char wanted[20] = { (char)(i + 1) };

        if (i + 'a' == 'i' || i + 'a' == 'j' || i + 'a' == 'm') /* not to be taken for Tab and Enter */
            snprintf(wanted, sizeof wanted, "\x1b[%d;5u", i + 'a');
        KEY('A' + i, B2H_CTRL, 0, wanted);
    }
    KEY('C', B2H_CTRL, 0, "\x03");
    KEY('D', B2H_CTRL, 0, "\x04");
    press_with(t, B2H_KEY_SPACE, B2H_CTRL, 0);
    CHECK(was_sent("\0", 1));
    KEY('A', B2H_ALT, 0, "\x1b" "a");
    KEY('.', B2H_ALT, 0, "\x1b.");
    KEY(0xC7, B2H_ALT, 0, "\x1b\xc3\xa7");
    KEY('A', B2H_ALT, 'a', "\x1b" "a");
    KEY('A', B2H_ALT | B2H_CTRL, 0, "\x1b\x01");
    KEY(B2H_KEY_LEFT, B2H_CTRL, 0, "\x1b[1;5D");
    KEY(B2H_KEY_TAB, B2H_SHIFT, 0, "\x1b[Z");
    KEY(B2H_KEY_BACKSPACE, B2H_ALT, 0, "\x1b\x7f");

    /* The Windows key, releases and repeats. */
    KEY('A', B2H_WINDOWS, 0, "");
    KEY(B2H_KEY_UP, B2H_WINDOWS, 0, "");
    sent_size = 0;
    terminal_key(t, &(B2hKeyEvent){ .key = 'A', .action = B2H_RELEASED, .character = 'a' });
    terminal_key(t, &(B2hKeyEvent){ .key = B2H_KEY_ENTER, .action = B2H_RELEASED });
    CHECK(sent_size == 0);
    terminal_key(t, &(B2hKeyEvent){ .key = 'A', .action = B2H_REPEATED, .character = 'a' });
    CHECK(SENT("a"));

    /* The number pad with characters, and when the program wants its codes. */
    for (int i = 0; i < 10; i++) {
        char digit[] = { (char)('0' + i), '\0' }, code[] = { '\x1b', 'O', (char)('p' + i), '\0' };

        KEY(B2H_KEY_PAD_0 + i, 0, (uint32_t)digit[0], digit);
        put(t, "\x1b=");
        KEY(B2H_KEY_PAD_0 + i, 0, (uint32_t)digit[0], code);
        put(t, "\x1b>");
    }
    KEY(B2H_KEY_PAD_POINT, 0, '.', ".");
    KEY(B2H_KEY_PAD_POINT, 0, ',', ","); /* of some layouts */
    KEY(B2H_KEY_PAD_PLUS, B2H_SHIFT, '+', "+");
    terminal_close(t);
}

/* ---- Sizes ---- */

static void test_sizes(void)
{
    Terminal *t;

    CHECK(terminal_create(0, 5, on_send, sent, &t) == ERROR_BAD_REQUEST && t == NULL);
    CHECK(terminal_create(5, 1001, on_send, sent, &t) == ERROR_BAD_REQUEST && t == NULL);
    t = create(1000, 1000);
    terminal_close(t);

    t = create(10, 4);
    CHECK(terminal_resize(t, 0, 4) == ERROR_BAD_REQUEST && terminal_resize(t, 10, 1001) == ERROR_BAD_REQUEST);
    put(t, "0123456789\r\nabc\r\n\r\nlast");
    CHECK(terminal_resize(t, 20, 6) == OK);
    CHECK(row_is(t, 20, 0, "0123456789") && row_is(t, 20, 1, "abc") && row_is(t, 20, 3, "last"));
    CHECK(row_is(t, 20, 4, "") && row_is(t, 20, 5, "") && cursor_is(t, 4, 3));
    CHECK(terminal_resize(t, 5, 6) == OK); /* cut */
    CHECK(row_is(t, 5, 0, "01234") && row_is(t, 5, 3, "last"));
    CHECK(terminal_resize(t, 20, 6) == OK);
    CHECK(row_is(t, 20, 0, "01234"));
    CHECK(terminal_resize(t, 20, 2) == OK); /* the cursor's line stays */
    CHECK(cursor_is(t, 4, 1) && row_is(t, 20, 1, "last"));
    terminal_close(t);

    /* What was set before is outside of the new size: the saved cursor, and the region that scrolls. */
    t = create(20, 10);
    put(t, "\x1b[10;20H\x1b" "7\x1b[6;9r");
    CHECK(terminal_resize(t, 5, 3) == OK);
    put(t, "\x1b[2J\x1b" "8x");
    CHECK(row_is(t, 5, 2, "    x") && cursor_is(t, 4, 2));
    put(t, "\x1b[2J\x1b[H1\r\n2\r\n3\r\n4");
    CHECK(row_is(t, 5, 0, "2") && row_is(t, 5, 2, "4"));
    terminal_close(t);

    /* To one cell and back, with the cursor at the end, in both screens. */
    for (int other = 0; other < 2; other++) {
        t = create(10, 4);
        put(t, "main");
        if (other)
            put(t, "\x1b[?1049h");
        put(t, "\x1b[4;1H0123456789");
        CHECK(cursor_is(t, 9, 3));
        CHECK(terminal_resize(t, 1, 1) == OK);
        CHECK(cursor_is(t, 0, 0) && terminal_cells(t)[0].character == '0');
        put(t, "\r\xe4\xb8\xad\xe4\xb8\xad");
        CHECK(terminal_cells(t)[0].character == 0x4E2D);
        CHECK(terminal_resize(t, 10, 4) == OK);
        put(t, "\x1b[2J\x1b[Hback");
        CHECK(row_is(t, 10, 0, "back"));
        if (other) {
            put(t, "\x1b[?1049l");
            CHECK(terminal_cells(t)[0].character != 'b');
        }
        terminal_close(t);
    }
}

static void test_changed(void)
{
    Terminal *t = create(10, 5);
    int first = -1, last = -1;

    CHECK(terminal_changed(t, &first, &last) && first == 0 && last == 4);
    CHECK(!terminal_changed(t, &first, &last));
    put(t, "\x1b[3;1Hx");
    CHECK(terminal_changed(t, &first, &last) && first == 2 && last == 2);
    CHECK(terminal_cells(t)[20].character == 'x'); /* each of the two doesn't take from the other */
    CHECK(!terminal_changed(t, &first, &last));
    put(t, "\x1b[2;1Hy");
    terminal_cells(t);
    put(t, "\x1b[4;1Hz");
    CHECK(terminal_changed(t, &first, &last) && first == 1 && last == 3);
    put(t, "\x1b[1;1H"); /* only the cursor */
    CHECK(!terminal_changed(t, &first, &last));
    put(t, "\x1b[5;1H\n");
    CHECK(terminal_changed(t, &first, &last) && first == 0 && last == 4);
    put(t, "\x1b[2;3r\x1b[3;1H\n\x1b[r");
    CHECK(terminal_changed(t, &first, &last) && first == 1 && last == 2);
    CHECK(terminal_resize(t, 10, 7) == OK);
    CHECK(terminal_changed(t, &first, &last) && first == 0 && last == 6);
    CHECK(terminal_resize(t, 10, 7) == OK); /* the same size */
    CHECK(!terminal_changed(t, &first, &last));
    terminal_close(t);
}

/* ---- The history ---- */

/* These lines, with their numbers, and the cursor after them. */
static void put_lines(Terminal *t, int from, int end)
{
    char text[20];

    for (int i = from; i < end; i++) {
        snprintf(text, sizeof text, "%d\r\n", i);
        put(t, text);
    }
}

/* The view, of 10 columns, begins with these lines. */
static bool view_is(Terminal *t, int first, int count)
{
    char text[20];

    for (int i = 0; i < count; i++) {
        snprintf(text, sizeof text, "%d", first + i);
        if (!row_is(t, 10, i, text)) {
            printf("row %d isn't %s\n", i, text);
            return false;
        }
    }
    return true;
}

static void press(Terminal *t, int key, uint32_t character)
{
    terminal_key(t, &(B2hKeyEvent){ .key = key, .action = B2H_PRESSED, .character = character });
}

static void test_history(void)
{
    Terminal *t = create(10, 4);
    TerminalCursor c;
    int first, last;

    terminal_look_back(t, 5); /* there is none */
    CHECK(cursor_is(t, 0, 0));
    put_lines(t, 0, 1500); /* 1497 to 1499 and an empty row are on the screen */
    CHECK(view_is(t, 1497, 3) && cursor_is(t, 0, 3));
    terminal_look_back(t, 2);
    CHECK(view_is(t, 1495, 4));
    terminal_cursor(t, &c);
    CHECK(!c.visible && c.row == 3);
    terminal_look_back(t, -1);
    CHECK(view_is(t, 1496, 4));
    terminal_look_back(t, 1000000);
    CHECK(view_is(t, 497, 4)); /* the first of 1,000 */
    terminal_look_back(t, -1000000);
    CHECK(view_is(t, 1497, 3) && row_is(t, 10, 3, ""));
    terminal_cursor(t, &c);
    CHECK(c.visible);
    terminal_look_back(t, 5);
    terminal_look_back(t, 0);
    CHECK(view_is(t, 1497, 3));

    /* New text doesn't move the view, until its lines are the oldest. */
    terminal_look_back(t, 10);
    CHECK(view_is(t, 1487, 4));
    terminal_changed(t, &first, &last);
    put_lines(t, 1500, 1550);
    CHECK(view_is(t, 1487, 4) && !terminal_changed(t, &first, &last));
    put_lines(t, 1550, 2487);
    CHECK(view_is(t, 1487, 4));
    terminal_look_back(t, 1000);
    CHECK(view_is(t, 1484, 4));
    put_lines(t, 2487, 2497);
    CHECK(view_is(t, 1494, 4) && terminal_changed(t, &first, &last) && first == 0 && last == 3);

    /* A key that sends something goes to the newest before it, and the others don't. */
    press(t, B2H_KEY_LEFT_SHIFT, 0);
    CHECK(view_is(t, 1494, 4) && SENT(""));
    press(t, 'A', 'a');
    CHECK(view_is(t, 2494, 3) && SENT("a"));
    terminal_look_back(t, 1);
    put(t, "\x1b[6n"); /* an answer isn't a key */
    CHECK(view_is(t, 2493, 4) && SENT("\x1b[4;1R"));

    put(t, "\x1b[3J"); /* empties it */
    CHECK(view_is(t, 2494, 3));
    terminal_look_back(t, 5);
    CHECK(view_is(t, 2494, 3) && cursor_is(t, 0, 3));
    terminal_close(t);
}

/* While looking back, part of the screen may be in view: what changes there shows. */
static void test_history_and_screen(void)
{
    Terminal *t = create(10, 4);
    int first, last;

    put_lines(t, 0, 10);
    terminal_look_back(t, 2);
    CHECK(view_is(t, 5, 4));
    terminal_changed(t, &first, &last);
    put(t, "\x1b[2;1Hx");
    CHECK(terminal_changed(t, &first, &last) && first == 3 && last == 3);
    CHECK(view_is(t, 5, 3) && row_is(t, 10, 3, "x"));
    put(t, "\x1b[3;1Hy"); /* below the view */
    CHECK(!terminal_changed(t, &first, &last));

    /* A region that scrolls: what is below it goes down in the view. */
    terminal_look_back(t, -1);
    CHECK(row_is(t, 10, 0, "6") && row_is(t, 10, 1, "7") && row_is(t, 10, 2, "x") && row_is(t, 10, 3, "y"));
    put(t, "\x1b[1;2r\x1b[2;1H\n\x1b[r");
    CHECK(row_is(t, 10, 0, "6") && row_is(t, 10, 1, "7") && row_is(t, 10, 2, "x") && row_is(t, 10, 3, ""));
    terminal_look_back(t, -1);
    CHECK(row_is(t, 10, 0, "7") && row_is(t, 10, 1, "x") && row_is(t, 10, 2, "") && row_is(t, 10, 3, "y"));
    terminal_close(t);

    /* A line that changed right before it left, and nobody had looked. */
    t = create(10, 2);
    put(t, "a\r\nb\r\nc");
    terminal_look_back(t, 1);
    CHECK(row_is(t, 10, 0, "a") && row_is(t, 10, 1, "b"));
    put(t, "\x1b[1;1HB\x1b[2;1H\n");
    CHECK(row_is(t, 10, 0, "a") && row_is(t, 10, 1, "B"));
    terminal_close(t);
}

static void test_history_cells(void)
{
    Terminal *t = create(10, 2);

    put(t, "\x1b[1;31;44mr\x1b[0;7mR\x1b[0;38;5;208mo\xe4\xb8\xad\xf0\x9f\x98\x80\r\n\n\n");
    terminal_look_back(t, 1000);
    CHECK(cell_is(t, 0, 'r', 9, 4, 0) && cell_is(t, 1, 'R', 0, 7, 0) && cell_is(t, 2, 'o', 208, 0, 0));
    CHECK(cell_is(t, 3, 0x4E2D, 208, 0, 0) && cell_is(t, 4, ' ', 208, 0, 0));
    CHECK(cell_is(t, 5, '?', 208, 0, 0) && cell_is(t, 6, ' ', 208, 0, 0) && cell_is(t, 7, ' ', 7, 0, 0));

    /* It comes back to the screen as it was, also cut in the middle of a wide character. */
    CHECK(terminal_resize(t, 10, 4) == OK);
    CHECK(cell_is(t, 0, 'r', 9, 4, 0) && cell_is(t, 1, 'R', 0, 7, 0) && cell_is(t, 2, 'o', 208, 0, 0));
    CHECK(cell_is(t, 3, 0x4E2D, 208, 0, 0) && cell_is(t, 4, ' ', 208, 0, 0) && cell_is(t, 7, ' ', 7, 0, 0));
    CHECK(terminal_resize(t, 10, 2) == OK && terminal_resize(t, 4, 4) == OK);
    CHECK(cell_is(t, 2, 'o', 208, 0, 0) && cell_is(t, 3, 0x4E2D, 208, 0, 0));
    terminal_close(t);
}

static void test_history_sizes(void)
{
    Terminal *t = create(10, 4);

    put_lines(t, 0, 20);
    terminal_look_back(t, 5);
    CHECK(terminal_resize(t, 10, 6) == OK); /* two come back, and the view is at the newest */
    CHECK(view_is(t, 15, 5) && cursor_is(t, 0, 5));
    terminal_look_back(t, 1000);
    CHECK(view_is(t, 0, 6));
    CHECK(terminal_resize(t, 10, 3) == OK); /* three go */
    CHECK(view_is(t, 18, 2) && cursor_is(t, 0, 2));
    terminal_look_back(t, 4);
    CHECK(view_is(t, 14, 3));
    CHECK(terminal_resize(t, 10, 40) == OK); /* all come */
    CHECK(view_is(t, 0, 20) && cursor_is(t, 0, 20));
    terminal_look_back(t, 1);
    CHECK(view_is(t, 0, 20));
    terminal_close(t);

    /* Each line keeps the width that it had. */
    t = create(5, 2);
    put(t, "abcde\r\n\n");
    CHECK(terminal_resize(t, 20, 2) == OK);
    put(t, "\x1b[2J\x1b[Habcdefghijklmnop\r\nq\r\nr\r\n");
    CHECK(terminal_resize(t, 10, 2) == OK);
    terminal_look_back(t, 2);
    CHECK(row_is(t, 10, 0, "abcdefghij") && row_is(t, 10, 1, "q"));
    terminal_look_back(t, 1000);
    CHECK(row_is(t, 10, 0, "abcde"));
    terminal_close(t);
}

/* The other screen gives no lines, and has no history. */
static void test_other_screen(void)
{
    Terminal *t = create(10, 4);

    put_lines(t, 0, 10);
    terminal_look_back(t, 3);
    put(t, "\x1b[?1049h\x1b[H");
    put_lines(t, 100, 120);
    CHECK(view_is(t, 117, 3)); /* it left the history */
    terminal_look_back(t, 3);
    CHECK(view_is(t, 117, 3));
    CHECK(terminal_resize(t, 10, 2) == OK); /* libvterm gives lines here, and they are of the wrong screen */
    put(t, "\x1b[?1049l");
    terminal_look_back(t, 1000);
    CHECK(view_is(t, 0, 2));
    terminal_look_back(t, -5);
    CHECK(view_is(t, 5, 2));
    terminal_close(t);
}

/* Without memory the oldest lines go, until there is enough. */
static void test_history_memory(void)
{
    Terminal *t = create(10, 2);

    put_lines(t, 0, 21); /* 0 to 19 are in the history */
    mallocs_to_fail = 3;
    put_lines(t, 21, 22);
    CHECK(mallocs_to_fail == 0);
    terminal_look_back(t, 1000);
    CHECK(view_is(t, 3, 2));

    mallocs_to_fail = 1000;
    put_lines(t, 22, 23);
    mallocs_to_fail = 0;
    CHECK(view_is(t, 22, 1) && row_is(t, 10, 1, "")); /* all went, and the new one too */
    put_lines(t, 23, 25);
    terminal_look_back(t, 1000);
    CHECK(view_is(t, 22, 2));
    terminal_close(t);
}

/* ---- The mouse ---- */

static bool mouse(Terminal *t, TerminalMouse event)
{
    return terminal_mouse(t, &event);
}

static void test_mouse(void)
{
    Terminal *t = create(20, 5);
    const TerminalMouse down = { .column = 3, .row = 1, .button = 1, .pressed = true };
    const TerminalMouse moved = { .column = 4, .row = 1 }, up = { .column = 4, .row = 1, .button = 1 };

    CHECK(!mouse(t, down) && !mouse(t, moved) && !mouse(t, up) && !mouse(t, (TerminalMouse){ .wheel = 1 }) && SENT(""));

    /* 1000: the buttons and the wheel. Places count from 1. */
    put(t, "\x1b[?1000h\x1b[?1006h");
    CHECK(mouse(t, down) && SENT("\x1b[<0;4;2M"));
    CHECK(mouse(t, moved) && SENT(""));
    CHECK(mouse(t, up) && SENT("\x1b[<0;5;2m"));
    CHECK(mouse(t, (TerminalMouse){ .column = 4, .row = 1, .wheel = 1 }) && SENT("\x1b[<64;5;2M"));
    CHECK(mouse(t, (TerminalMouse){ .wheel = -1, .held = B2H_CTRL }) && SENT("\x1b[<81;1;1M"));
    CHECK(mouse(t, (TerminalMouse){ .button = 2, .pressed = true, .held = B2H_SHIFT }) && SENT("\x1b[<6;1;1M"));
    CHECK(mouse(t, (TerminalMouse){ .button = 2 }) && SENT("\x1b[<2;1;1m"));
    CHECK(mouse(t, (TerminalMouse){ .button = 3, .pressed = true }) && SENT("\x1b[<1;1;1M"));
    CHECK(mouse(t, (TerminalMouse){ .button = 3 }) && SENT("\x1b[<1;1;1m"));
    CHECK(mouse(t, (TerminalMouse){ .button = 4, .pressed = true }) && SENT("")); /* xterm has no code for it */
    CHECK(mouse(t, (TerminalMouse){ .column = 99, .row = -1, .button = 1, .pressed = true }) && SENT("\x1b[<0;20;1M"));
    CHECK(mouse(t, (TerminalMouse){ .column = 99, .row = 99, .button = 1 }) && SENT("\x1b[<0;20;5m"));

    /* 1002: movement too, while a button is held. */
    put(t, "\x1b[?1002h");
    CHECK(mouse(t, moved) && SENT(""));
    CHECK(mouse(t, down) && SENT("\x1b[<0;4;2M"));
    CHECK(mouse(t, moved) && SENT("\x1b[<32;5;2M"));
    CHECK(mouse(t, moved) && SENT("")); /* in the same cell */
    CHECK(mouse(t, up) && SENT("\x1b[<0;5;2m"));

    /* 1003: all movement. */
    put(t, "\x1b[?1003h");
    CHECK(mouse(t, (TerminalMouse){ .column = 7, .row = 2 }) && SENT("\x1b[<35;8;3M"));

    /* Without 1006, the old form. */
    put(t, "\x1b[?1006l\x1b[?1000h");
    CHECK(mouse(t, down) && SENT("\x1b[M $\""));
    CHECK(mouse(t, up) && SENT("\x1b[M#%\""));

    /* Looking back: the rows of the screen, and the first one for what is above it. The view stays. */
    put(t, "\x1b[?1006h");
    put_lines(t, 0, 10);
    terminal_look_back(t, 2);
    CHECK(mouse(t, (TerminalMouse){ .row = 3, .button = 1, .pressed = true }) && SENT("\x1b[<0;1;2M"));
    CHECK(mouse(t, (TerminalMouse){ .row = 0, .button = 1 }) && SENT("\x1b[<0;1;1m"));
    CHECK(row_is(t, 20, 0, "4"));
    terminal_look_back(t, 0);

    /* What was pressed before the program asks is known when it does. A reset forgets that it asked. */
    put(t, "\x1b[?1000l");
    CHECK(!mouse(t, down) && SENT(""));
    put(t, "\x1b[?1002h");
    CHECK(mouse(t, moved) && SENT("\x1b[<32;5;2M"));
    put(t, "\x1b" "c");
    CHECK(!mouse(t, up) && !mouse(t, down) && SENT(""));
    terminal_close(t);
}

static void test_no_memory(void)
{
    Terminal *t;
    int fails = 0;

    for (;; fails++) {
        mallocs_left = fails;

        Error e = terminal_create(20, 5, on_send, sent, &t);

        mallocs_left = -1;
        if (e == OK)
            break;
        CHECK(e == ERROR_NO_MEMORY && t == NULL);
    }
    CHECK(fails > 10); /* what libvterm takes is in it */

    put(t, "before\x1b[?1049hother");
    for (int smaller = 0; smaller < 2; smaller++) {
        int columns = smaller ? 10 : 30, rows = smaller ? 3 : 8, had = smaller ? 30 : 20;

        for (fails = 0;; fails++) {
            mallocs_left = fails;

            Error e = terminal_resize(t, columns, rows);
            int left = mallocs_left;

            mallocs_left = -1;
            if (e == OK) {
                CHECK(left == 0); /* so libvterm took nothing that wasn't prepared */
                break;
            }
            CHECK(e == ERROR_NO_MEMORY);
            CHECK(row_is(t, had, 0, "      other"));
        }
        CHECK(fails == 7);
        CHECK(smaller ? row_is(t, 10, 0, "      othe") : row_is(t, 30, 0, "      other"));
    }
    terminal_close(t);
}

int main(void)
{
    test_text();
    test_characters();
    test_split();
    test_random();
    test_colors();
    test_keys();
    test_sizes();
    test_changed();
    test_history();
    test_history_and_screen();
    test_history_cells();
    test_history_sizes();
    test_other_screen();
    test_history_memory();
    test_mouse();
    test_no_memory();
    printf("RESULT: %s\n", failures ? "failed" : "ok");
    return failures != 0;
}

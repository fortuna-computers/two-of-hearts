/* What the editor draws, on a screen of the test's own. The terminal gets the same, and nobody
 * reads it. */
#include <fcntl.h>
#include <unistd.h>

#include "../kshell/editor.h"
#include "kernel.h"
#include "test.h"

#define TEXT_SCREEN_COLUMNS 100
#define TEXT_SCREEN_ROWS 12
#include "../kshell/text-screen.h"

static TextScreen shown, wanted;
static Editor e;
static int console, nowhere;

static bool same_screens(void)
{
    return shown.cursor_column == wanted.cursor_column && shown.cursor_row == wanted.cursor_row &&
           shown.cursor_visible == wanted.cursor_visible &&
           memcmp(shown.cells, wanted.cells, sizeof shown.cells) == 0;
}

/* Only while drawing: what fails must be read. */
static void quiet(bool on)
{
    dup2(on ? nowhere : console, STDOUT_FILENO);
}

static void show(void)
{
    quiet(true);
    editor_show(&e);
    quiet(false);
}

/* The view writes on `shown` from here on. */
static void open_screen(unsigned columns, unsigned rows)
{
    shown.columns = columns;
    shown.rows = rows;
    text_screen = &shown;
    quiet(true);
    CHECK(view_open_crashed(&text_screen_driver, true));
    quiet(false);
}

static void open_text(const char *text, unsigned columns, unsigned rows)
{
    editor_close(&e);
    open_screen(columns, rows);
    editor_open(&e, "a.txt", heap_text(text), strlen(text), columns, rows);
    show();
}

static void press(KshellKey key, int times)
{
    while (times-- > 0)
        editor_key(&e, key);
    show();
}

static void type(const char *text)
{
    for (; *text; text++)
        press((unsigned char)*text, 1);
}

/* The rows of the text, each with '\n' at its end, and the last row, where what is typed comes after
 * "Search: ". A "<" at the left and a ">" at the right are marks. */
static void check_screen(const char *rows, const char *status, unsigned column, unsigned row,
                         int line)
{
    static Display display;
    size_t title = strncmp(status, "Search: ", 8) == 0 ? 8 : strlen(status);
    wanted.columns = e.columns;
    wanted.rows = e.rows;
    text_screen = &wanted;
    CHECK(display_open_crashed(&display, &text_screen_driver) == OK);
    for (unsigned y = 0; *rows; y++) {
        size_t size = strcspn(rows, "\n");

        display_move(&display, 0, y);
        for (size_t at = 0, next; at < size; at = next) {
            bool mark = (at == 0 && rows[at] == '<') || (at + 1 == size && rows[at] == '>');

            next = utf8_next(rows, size, at);
            display_write(&display, mark ? COLOR_DIM : COLOR_NORMAL, rows + at, next - at);
        }
        rows += size + 1;
    }
    display_move(&display, 0, e.rows - 1);
    display_write(&display, COLOR_TITLE, status, title);
    display_write(&display, COLOR_NORMAL, status + title, strlen(status + title));
    display_move(&display, column, row);
    text_screen = &shown;
    test_check(same_screens(), __FILE__, line, "the right screen");
    test_check(text_screen_refused == 0, __FILE__, line, "no call refused");
}
#define SCREEN(rows, status, column, row) check_screen(rows, status, column, row, __LINE__)

static void test_status(void)
{
    open_text("ab\ncd\n", 100, 5);
    SCREEN("ab\ncd\n",
           "a.txt 1:1 of 3  Ctrl-S save, Ctrl-Q leave, Ctrl-F search, Ctrl-K cut, Ctrl-U paste", 0, 0);
    press(KEY_DOWN, 1);
    press('x', 1);
    SCREEN("ab\nxcd\n",
           "a.txt * 2:2 of 3  Ctrl-S save, Ctrl-Q leave, Ctrl-F search, Ctrl-K cut, Ctrl-U paste", 1, 1);
    press(KEY_CTRL('Q'), 1);
    SCREEN("ab\nxcd\n", "Leave without saving? y or n", 1, 1);
    press('n', 1);
    e.read_only = true;
    press('x', 1);
    SCREEN("ab\nxcd\n", "read only", 1, 1);

    open_text("ab\ncd\n", 20, 4);
    SCREEN("ab\ncd\n", "a.txt 1:1 of 3  Ctr", 0, 0);
    e.name = "\u00e3\u20ac\n\033[31m.txt";
    press(KEY_DOWN, 1);
    SCREEN("ab\ncd\n", "\u00e3\u20ac??[31m.txt 2:1 of", 0, 1);
}

static void test_search_row(void)
{
    open_text("ab\ncd\n", 40, 4);
    press(KEY_CTRL('F'), 1);
    type("cd");
    SCREEN("ab\ncd\n", "Search: cd", 10, 3);
    press(KEY_LEFT, 1);
    SCREEN("ab\ncd\n", "Search: cd", 9, 3);
    press(KEY_ENTER, 1);
    SCREEN("ab\ncd\n", "a.txt 2:1 of 3  Ctrl-S save, Ctrl-Q lea", 0, 1);
    press(KEY_CTRL('F'), 1); /* the last text is still there */
    SCREEN("ab\ncd\n", "Search: cd", 10, 3);
    press(KEY_ENTER, 1);
    SCREEN("ab\ncd\n", "found from the top", 0, 1);
}

static void test_lines(void)
{
    open_text("0123456789012345678901234\n01234567890123456789\nabc\n\n\tx\ty\n", 20, 7);
    SCREEN("0123456789012345678>\n01234567890123456789\nabc\n\n    x   y\n", "a.txt 1:1 of 6  Ctr",
           0, 0);
    press(KEY_END, 1);
    CHECK(e.left == 6);
    SCREEN("<789012345678901234\n<7890123456789\n<\n\n< y\n", "a.txt 1:26 of 6  Ct", 19, 0);
    press(KEY_HOME, 1);
    SCREEN("0123456789012345678>\n01234567890123456789\nabc\n\n    x   y\n", "a.txt 1:1 of 6  Ctr",
           0, 0);

    /* What can't be shown, with "\r\n" at the end, and a '\r' alone. */
    open_text("a\033[31mb\x19\u4e2d\u00e3\U0001f600\r\nc\rd\r\n", 20, 4);
    SCREEN("a?[31mb??\u00e3?\nc?d\n", "a.txt 1:1 of 3  Ctr", 0, 0);

    /* A tab across the last column, and one that ends there. */
    open_text("123456789012345678\tx\n1234567890123456\t\n", 20, 4);
    SCREEN("123456789012345678 >\n1234567890123456    \n", "a.txt 1:1 of 3  Ctr", 0, 0);
}

static void test_scrolling(void)
{
    open_text("1\n2\n3\n4\n5", 20, 4);
    SCREEN("1\n2\n3\n", "a.txt 1:1 of 5  Ctr", 0, 0);
    press(KEY_DOWN, 3);
    SCREEN("2\n3\n4\n", "a.txt 4:1 of 5  Ctr", 0, 2);
    press(KEY_CTRL('K'), 1);
    SCREEN("2\n3\n5\n", "a.txt * 4:1 of 4  C", 0, 2);
    press(KEY_CTRL('K'), 1);
    SCREEN("2\n3\n\n", "a.txt * 4:1 of 4  C", 0, 2);
    press(KEY_UP, 1);
    press(KEY_ENTER, 1);
    SCREEN("2\n\n3\n", "a.txt * 4:1 of 5  C", 0, 2);
}

static void test_resize(void)
{
    open_text("1\n2\n3\n4\n5\n012345678901234567890123456789", 40, 8);
    press(KEY_PAGE_DOWN, 1);
    press(KEY_END, 1);
    open_screen(20, 4);
    editor_resize(&e, 20, 4);
    show();
    CHECK(e.left == 12);
    SCREEN("<\n<\n<34567890123456789\n", "a.txt 6:31 of 6  Ct", 18, 2);
    open_screen(40, 8);
    editor_resize(&e, 40, 8);
    press(KEY_HOME, 1);
    CHECK(e.left == 0 && e.line == 6);
}

/* After each key, what was drawn by pieces must be equal to the whole. */
static void test_pieces(unsigned columns, unsigned rows, int keys)
{
    bool same = true;

    open_text("", columns, rows);
    for (int i = 0; i < keys && same; i++) {
        KshellKey key = random_key();

        if (e.size > 3000)
            key = KEY_CTRL('K');
        editor_key(&e, key);
        if (random_below(4) == 0) /* sometimes only after several */
            continue;
        show();
        wanted = shown;
        editor_resize(&e, columns, rows);
        show();
        same = same_screens() && text_screen_refused == 0;
    }
    CHECK(same);
}

void kernel_main(void)
{
    console = dup(STDOUT_FILENO);
    nowhere = open("/dev/null", O_WRONLY);
    CHECK(console >= 0 && nowhere >= 0);
    view_prepare();
    test_status();
    test_search_row();
    test_lines();
    test_scrolling();
    test_resize();
    test_pieces(20, 4, 5000);
    test_pieces(40, 10, 5000);
    editor_close(&e);
    test_end();
}

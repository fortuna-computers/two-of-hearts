/* The grid of characters, on a screen of the test's own, which refuses what doesn't fit. */
#include "utilities/font.h"
#include "internal.h"
#include "kernel.h"
#include "test.h"

#define TEXT_SCREEN_COLUMNS 40
#define TEXT_SCREEN_ROWS 4
#include "text-screen.h"

#define COLUMNS 14
#define ROWS TEXT_SCREEN_ROWS

static TextScreen screen;
static Display display;

static void open_display_of(unsigned columns)
{
    screen.columns = columns;
    screen.rows = ROWS;
    text_screen = &screen;
    CHECK(display_open_crashed(&display, &text_screen_driver) == OK);
}

static void open_display(void)
{
    open_display_of(COLUMNS);
}

/* Is this cell that character, in this color, and is the cursor there or not? */
static bool is_cell(unsigned column, unsigned row, uint32_t character, uint8_t color, bool cursor)
{
    TextCell cell = screen.cells[row][column];
    bool has_cursor = screen.cursor_visible && screen.cursor_column == column &&
                      screen.cursor_row == row;

    return cell.character == character && cell.ink == color && cell.paper == 0 &&
           has_cursor == cursor;
}

/* The whole screen: rows ends each row with a '\n', and what it doesn't have is empty. The color is
 * the normal one. */
static void check_screen(const char *rows, unsigned cursor_column, unsigned cursor_row, int line)
{
    int wrong = 0;

    for (unsigned row = 0; row < ROWS; row++) {
        for (unsigned column = 0; column < display.columns; column++) {
            char c = *rows && *rows != '\n' ? *rows++ : ' ';
            if (!is_cell(column, row, (unsigned char)c, COLOR_NORMAL,
                         column == cursor_column && row == cursor_row))
                wrong++;
        }
        if (*rows == '\n')
            rows++;
    }
    test_check(wrong == 0, __FILE__, line, "the right cells");
    test_check(text_screen_refused == 0, __FILE__, line, "no call refused");
}

#define SCREEN(rows, column, row) check_screen(rows, column, row, __LINE__)

static void write_text(const char *text)
{
    display_write(&display, COLOR_NORMAL, text, strlen(text));
}

static void test_font(void)
{
    static const uint8_t letter[FONT_HEIGHT] = { 0,    0,    0x10, 0x28, 0x44, 0xc4, 0xfc,
                                                 0xc4, 0xc4, 0xc4, 0xc4, 0,    0,    0 };

    CHECK(memcmp(font_shape('A'), letter, sizeof letter) == 0);
    CHECK(font_shape(0x4e00) == font_shape('?'));
    CHECK(font_shape(UTF8_INVALID) == font_shape('?'));
    CHECK(font_shape(0x7f) == font_shape('?'));
    CHECK(font_shape('~') == font_shape('?') + ('~' - '?') * FONT_HEIGHT);
    CHECK(font_shape(0xe0b6) == font_shape('?') + (383 - '?') * FONT_HEIGHT); /* the last one */
    CHECK(font_shape(0xe0b7) == font_shape('?'));
}

static void test_write(void)
{
    open_display();
    CHECK(display.columns == COLUMNS && display.rows == ROWS);
    SCREEN("", 0, 0);
    write_text("A");
    SCREEN("A", 1, 0);
    write_text("b\n\nc\n");
    SCREEN("Ab\n\nc\n", 0, 3);

    open_display();
    display_write(&display, COLOR_RED, "x\u00e3\u4e00\xff", 7);
    CHECK(is_cell(0, 0, 'x', COLOR_RED, false));
    CHECK(is_cell(1, 0, 0xe3, COLOR_RED, false));
    CHECK(is_cell(2, 0, '?', COLOR_RED, false));
    CHECK(is_cell(3, 0, '?', COLOR_RED, false));
    display_move(&display, 0, 0);
    CHECK(is_cell(0, 0, 'x', COLOR_RED, true));
    display_move(&display, 5, 1);
    CHECK(is_cell(0, 0, 'x', COLOR_RED, false));

    display_move(&display, 0, 0);
    write_text("\u2588");
    CHECK(is_cell(0, 0, 0x2588, COLOR_NORMAL, false));
}

/* The cells go to the screen 32 at a time, and at the end of a row. */
static void test_long(void)
{
    open_display_of(TEXT_SCREEN_COLUMNS);
    write_text("abcdefghijklmnopqrstuvwxyz012345"); /* exactly 32 */
    SCREEN("abcdefghijklmnopqrstuvwxyz012345", 32, 0);
    write_text("\n0123456789012345678901234567890123456");
    SCREEN("abcdefghijklmnopqrstuvwxyz012345\n0123456789012345678901234567890123456", 37, 1);

    open_display_of(TEXT_SCREEN_COLUMNS); /* the row ends in the middle of the second 32 */
    write_text("0123456789012345678901234567890123456789abcdefghij");
    SCREEN("0123456789012345678901234567890123456789\nabcdefghij", 10, 1);
    display_move(&display, 0, 0);
    display_restart_line(&display);
    SCREEN("\nabcdefghij", 0, 0);
}

static void test_edges(void)
{
    open_display();
    write_text("12345678901234"); /* a full row: the next one starts only with more text */
    SCREEN("12345678901234", 13, 0);
    write_text("\n");
    SCREEN("12345678901234\n", 0, 1);
    write_text("12345678901234x");
    SCREEN("12345678901234\n12345678901234\nx", 1, 2);

    display_move(&display, 13, 3);
    write_text("z");
    SCREEN("12345678901234\n12345678901234\nx\n             z", 13, 3);
    write_text("y");
    SCREEN("12345678901234\nx\n             z\ny", 1, 3);
    display_move(&display, 100, 100);
    SCREEN("12345678901234\nx\n             z\ny", 13, 3);
}

static void test_scroll(void)
{
    open_display();
    write_text("1\n2\n3\n4");
    SCREEN("1\n2\n3\n4", 1, 3);
    write_text("\n");
    SCREEN("2\n3\n4\n", 0, 3);
    write_text("5\n6\n7");
    SCREEN("4\n5\n6\n7", 1, 3);
}

static void test_line(void)
{
    open_display();
    write_text("one\ntwo");
    display_move_in_line(&display, 1);
    SCREEN("one\ntwo", 1, 1);
    write_text("W");
    SCREEN("one\ntWo", 2, 1);
    display_restart_line(&display);
    SCREEN("one\n", 0, 1);
}

static void test_clear(void)
{
    open_display();
    write_text("1\n2\n3\n4\n12345678901234");
    display_clear(&display);
    SCREEN("", 0, 0);
    write_text("a");
    SCREEN("a", 1, 0);
}

void kernel_main(void)
{
    test_font();
    test_write();
    test_edges();
    test_scroll();
    test_line();
    test_clear();
    test_long();
    test_end();
}

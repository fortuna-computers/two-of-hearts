/* The grid of characters, on a framebuffer of the test's own: what is around it must not change. */
#include "utilities/font.h"
#include "internal.h"
#include "kernel.h"
#include "test.h"

/* Neither side is a multiple of a character's: 14 columns and 4 rows, and some pixels more. */
#define WIDTH 101
#define HEIGHT 61
#define COLUMNS 14
#define ROWS 4
#define LINE 112
#define GUARD 64
#define JUNK 0xa5

static uint8_t memory[GUARD + LINE * HEIGHT + GUARD];
static uint8_t *const pixels = memory + GUARD;
static Display display;

static void open_display(void)
{
    memset(memory, JUNK, sizeof memory);
    display_open(&display, &(Framebuffer){ .pixels = pixels, .bytes_per_line = LINE }, WIDTH, HEIGHT);
}

/* Is this cell that character, in this color, or the cursor over it? */
static bool is_cell(unsigned column, unsigned row, uint32_t character, uint8_t color, bool cursor)
{
    const uint8_t *shape = font_shape(character);

    for (unsigned y = 0; y < FONT_HEIGHT; y++)
        for (unsigned x = 0; x < FONT_WIDTH; x++) {
            bool ink = (shape[y] >> (7 - x) & 1) != cursor;
            if (pixels[(row * FONT_HEIGHT + y) * LINE + column * FONT_WIDTH + x] !=
                (ink ? color : 0))
                return false;
        }
    return true;
}

/* The whole screen: rows ends each row with a '\n', and what it doesn't have is empty. The color is
 * the normal one. Also checks what isn't a cell. */
static void check_screen(const char *rows, unsigned cursor_column, unsigned cursor_row, int line)
{
    int wrong = 0;

    for (unsigned row = 0; row < ROWS; row++) {
        for (unsigned column = 0; column < COLUMNS; column++) {
            char c = *rows && *rows != '\n' ? *rows++ : ' ';
            if (!is_cell(column, row, (unsigned char)c, COLOR_NORMAL,
                         column == cursor_column && row == cursor_row))
                wrong++;
        }
        if (*rows == '\n')
            rows++;
    }
    test_check(wrong == 0, __FILE__, line, "the right cells");

    wrong = 0;
    for (size_t i = 0; i < sizeof memory; i++) {
        bool inside = i >= GUARD && i < GUARD + LINE * HEIGHT;
        size_t x = (i - GUARD) % LINE, y = (i - GUARD) / LINE;
        if (!inside || x >= WIDTH)
            wrong += memory[i] != JUNK;
        else if (x >= COLUMNS * FONT_WIDTH || y >= ROWS * FONT_HEIGHT)
            wrong += memory[i] != 0;
    }
    test_check(wrong == 0, __FILE__, line, "nothing else drawn");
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

    display_move(&display, 0, 0); /* a cell without any black */
    write_text("\u2588");
    display_move(&display, 0, 0);
    display_move(&display, 1, 0);
    CHECK(is_cell(0, 0, 0x2588, COLOR_NORMAL, false));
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

void kernel_main(void)
{
    test_font();
    test_write();
    test_edges();
    test_scroll();
    test_line();
    test_end();
}

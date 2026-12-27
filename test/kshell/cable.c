/* A terminal's bytes to keys, and what it can show. */
#include "internal.h"
#include "kernel.h"
#include "test.h"

static CableParser parser;

/* Gives these bytes to the parser and compares all the keys that come out. */
static void check_keys(const char *bytes, const KshellKey *keys, unsigned count, int line)
{
    unsigned got = 0;
    KshellKey key;

    for (; *bytes; bytes++)
        if (cable_parse(&parser, (unsigned char)*bytes, &key)) {
            test_check(got < count && keys[got] == key, __FILE__, line, "the right key");
            got++;
        }
    test_check(got == count, __FILE__, line, "the right number of keys");
}

#define KEYS(bytes, ...) \
    check_keys(bytes, (const KshellKey[]){ __VA_ARGS__ }, \
               sizeof((const KshellKey[]){ __VA_ARGS__ }) / sizeof(KshellKey), __LINE__)
#define NO_KEYS(bytes) check_keys(bytes, NULL, 0, __LINE__)

static void test_text(void)
{
    KEYS("aZ ~", 'a', 'Z', ' ', '~');
    KEYS("\r\n\t\b\x7f", KEY_ENTER, KEY_ENTER, KEY_TAB, KEY_BACKSPACE, KEY_BACKSPACE);
    KEYS("\x04\x15", KEY_CTRL('D'), KEY_CTRL('U'));
    KEYS("\001z", KEY_SCRIPT, 'z');
    KEYS("\u00e3\u20ac\U0001f600", 0xe3, 0x20ac, 0x1f600);
    NO_KEYS("\xc3"); /* cut in two */
    KEYS("\xa3", 0xe3);
    KEYS("\xe2\x82z", 'z');
    KEYS("\x80\xffz", 'z');
    KEYS("\xed\xa0\x80z", 'z');
}

static void test_codes(void)
{
    KEYS("\033[A\033[B\033[C\033[D", KEY_UP, KEY_DOWN, KEY_RIGHT, KEY_LEFT);
    KEYS("\033OA\033OB\033OH\033OF", KEY_UP, KEY_DOWN, KEY_HOME, KEY_END);
    KEYS("\033[H\033[F\033[1~\033[4~\033[7~\033[8~", KEY_HOME, KEY_END, KEY_HOME, KEY_END,
         KEY_HOME, KEY_END);
    KEYS("\033[3~\033[5~\033[6~", KEY_DELETE, KEY_PAGE_UP, KEY_PAGE_DOWN);
    KEYS("\033[1;5Cx", KEY_RIGHT, 'x'); /* with Ctrl */

    NO_KEYS("\033");
    NO_KEYS("[");
    KEYS("A", KEY_UP);

    KEYS("\033[2~\033[15~\033[?25h\033[1;2;3;4zx\033OPy", 'x', 'y'); /* unknown ones */
    KEYS("\033[99999999999~z", 'z');
    KEYS("\033qz", 'z'); /* Alt and a key */
    KEYS("\033[\033[A", KEY_UP);
    KEYS("\xc3\033[A", KEY_UP);
}

static void test_escape(void)
{
    KshellKey key = 0;

    CHECK(!cable_parse_silence(&parser, &key));
    NO_KEYS("\033");
    CHECK(cable_parse_silence(&parser, &key) && key == KEY_ESCAPE);
    CHECK(!cable_parse_silence(&parser, &key));
    KEYS("[", '[');
    KEYS("\033\033[A", KEY_ESCAPE, KEY_UP);
    NO_KEYS("\033[");
    CHECK(!cable_parse_silence(&parser, &key));
    KEYS("A", KEY_UP);
}

static void test_size(void)
{
    CHECK(parser.rows == 0 && parser.columns == 0);
    KEYS("a\033[38;137Rb", 'a', 'b');
    CHECK(parser.rows == 38 && parser.columns == 137);
}

static void test_can_show(void)
{
    static const uint32_t yes[] = { ' ', '~', 0xa0, 0xe3, 0x3b1, 0x416, 0x20ac, 0x2500, 0x2588 };
    static const uint32_t no[] = { 0, '\n', 0x1b, 0x7f, 0x9b, 0x301, 0x200b, 0x202e, 0x4e2d,
                                   0xac00, 0xfeff, 0x1f600, UTF8_INVALID };

    for (size_t i = 0; i < sizeof yes / sizeof yes[0]; i++)
        CHECK(cable_can_show(yes[i]));
    for (size_t i = 0; i < sizeof no / sizeof no[0]; i++)
        CHECK(!cable_can_show(no[i]));
}

void kernel_main(void)
{
    test_size();
    test_text();
    test_codes();
    test_escape();
    test_can_show();
    test_end();
}

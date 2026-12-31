/* Kshell's line, its history, and UTF-8. */
#include "internal.h"
#include "kernel.h"
#include "test.h"

static KshellLine line;

static bool is(const char *text, size_t cursor)
{
    bool ok = strcmp(line.text, text) == 0 && line.size == strlen(text) && line.cursor == cursor;

    if (!ok) {
        test_print("the line is: ");
        test_print(line.text);
        test_print("\n");
    }
    return ok;
}

static void put(const char *text, size_t cursor)
{
    line_set(&line, text);
    line.cursor = cursor;
}

static void test_utf8(void)
{
    static const uint32_t characters[] = { 'a', 0x7f, 0x80, 0xe3, 0x7ff, 0x800, 0x20ac, 0xffff,
                                           0x10000, 0x10ffff };
    static const char *const wrong[] = { "\x80", "\xc3", "\xc3z", "\xc0\xaf", "\xe0\x80\xaf",
                                         "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xff", "\xe2\x82" };
    char bytes[4];
    uint32_t c;

    for (size_t i = 0; i < sizeof characters / sizeof characters[0]; i++) {
        size_t size = utf8_encode(characters[i], bytes);
        CHECK(utf8_size((unsigned char)bytes[0]) == size);
        CHECK(utf8_decode(bytes, size, &c) == size && c == characters[i]);
    }
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(utf8_decode(wrong[i], strlen(wrong[i]), &c) == 1 && c == UTF8_INVALID);
}

static void test_keys(void)
{
    line_set(&line, "");
    CHECK(line_key(&line, 'a') && is("a", 1));
    CHECK(line_key(&line, 0xe3) && is("a\u00e3", 3));
    CHECK(line_key(&line, 'c') && is("a\u00e3c", 4));

    CHECK(!line_key(&line, KEY_RIGHT) && is("a\u00e3c", 4));
    CHECK(!line_key(&line, KEY_LEFT) && is("a\u00e3c", 3));
    CHECK(!line_key(&line, KEY_LEFT) && is("a\u00e3c", 1));
    CHECK(line_key(&line, 'x') && is("ax\u00e3c", 2));
    CHECK(!line_key(&line, KEY_RIGHT) && is("ax\u00e3c", 4));
    CHECK(line_key(&line, KEY_BACKSPACE) && is("axc", 2));
    CHECK(line_key(&line, KEY_DELETE) && is("ax", 2));
    CHECK(!line_key(&line, KEY_DELETE) && is("ax", 2));

    CHECK(!line_key(&line, KEY_HOME) && is("ax", 0));
    CHECK(!line_key(&line, KEY_LEFT) && is("ax", 0));
    CHECK(!line_key(&line, KEY_BACKSPACE) && is("ax", 0));
    CHECK(line_key(&line, 0x20ac) && is("\u20acax", 3));
    CHECK(!line_key(&line, KEY_HOME) && line_key(&line, KEY_DELETE) && is("ax", 0));
    CHECK(!line_key(&line, KEY_END) && is("ax", 2));

    put("abc", 1);
    CHECK(line_key(&line, KEY_CTRL('U')) && is("", 0));
    CHECK(!line_key(&line, KEY_CTRL('U')) && is("", 0));
    CHECK(!line_key(&line, KEY_CTRL('A')) && !line_key(&line, KEY_PAGE_UP) &&
          !line_key(&line, KEY_ESCAPE) && is("", 0));
}

static void test_longest(void)
{
    line_set(&line, "");
    for (int i = 0; i < LINE_BYTES - 1; i++)
        CHECK(line_key(&line, 'a'));
    CHECK(!line_key(&line, 0xe3) && line.size == LINE_BYTES - 1); /* half of it would fit */
    CHECK(line_key(&line, 'z') && line.size == LINE_BYTES);
    CHECK(!line_key(&line, 'z') && line.size == LINE_BYTES && line.cursor == LINE_BYTES);
    CHECK(line.text[LINE_BYTES - 1] == 'z' && line.text[LINE_BYTES] == '\0');
}

/* What shows in this width, with the cursor before the letter at this position. */
static void check_visible(unsigned width, size_t cursor, const char *shown, unsigned column)
{
    size_t end;

    line.cursor = cursor;
    CHECK(line_visible(&line, width, &end) == column);
    CHECK(end - line.first == strlen(shown) &&
          memcmp(line.text + line.first, shown, strlen(shown)) == 0);
}

static void test_visible(void)
{
    line_set(&line, "abcdefgh");
    check_visible(9, 8, "abcdefgh", 8);
    check_visible(5, 8, "efgh", 4);
    check_visible(5, 6, "efgh", 2);
    check_visible(5, 4, "efgh", 0);
    check_visible(5, 3, "defgh", 0);
    check_visible(5, 0, "abcde", 0);
    check_visible(5, 4, "abcde", 4);
    check_visible(5, 5, "bcdef", 4);

    /* Deleting at the end brings back what was hidden. */
    check_visible(5, 8, "efgh", 4);
    line_key(&line, KEY_BACKSPACE);
    check_visible(5, 7, "defg", 4);

    line_set(&line, "\u00e1\u00e9\u00ed\u00f3");
    check_visible(3, 8, "\u00ed\u00f3", 2);
    check_visible(3, 0, "\u00e1\u00e9\u00ed", 0);
}

/* What a hidden line shows has as many columns as its characters, and it is edited as any other. */
static void test_hidden(void)
{
    line_set(&line, "");
    line.hidden = true;
    CHECK(line_key(&line, 'a') && line_key(&line, 0xe3) && line_key(&line, 'c') && is("a\u00e3c", 4));
    CHECK(!line_key(&line, KEY_LEFT) && line_key(&line, KEY_BACKSPACE) && is("ac", 1));
    CHECK(line.hidden);
    check_visible(5, 2, "ac", 2);
    line_set(&line, "");
    CHECK(!line.hidden);
}

static KshellHistory history;

static void test_history(void)
{
    char text[8];

    line_set(&line, "draft");
    history_up(&history, &line);
    history_down(&history, &line);
    CHECK(is("draft", 5));

    history_add(&history, "one");
    history_add(&history, "two");
    history_add(&history, "two");
    history_add(&history, "");
    history_add(&history, "  ");
    CHECK(history.count == 2);

    history_up(&history, &line);
    CHECK(is("two", 3));
    history_up(&history, &line);
    history_up(&history, &line); /* the oldest one stays */
    CHECK(is("one", 3));
    history_down(&history, &line);
    CHECK(is("two", 3));
    history_down(&history, &line);
    history_down(&history, &line);
    CHECK(is("draft", 5));

    /* One that was changed is the new draft, and the history keeps the old one. */
    history_up(&history, &line);
    CHECK(line_key(&line, 's'));
    history_changed(&history);
    history_up(&history, &line);
    CHECK(is("two", 3));
    history_down(&history, &line);
    CHECK(is("twos", 4));

    for (int i = 0; i < KSHELL_HISTORY_LINES + 3; i++) {
        snprintf(text, sizeof text, "%d", i);
        history_add(&history, text);
    }
    CHECK(history.count == KSHELL_HISTORY_LINES);
    for (int i = 0; i < KSHELL_HISTORY_LINES + 3; i++)
        history_up(&history, &line);
    CHECK(is("3", 1));
    for (int i = 0; i < KSHELL_HISTORY_LINES; i++)
        history_down(&history, &line);
    CHECK(is("twos", 4));

    /* The longest line fits everywhere. */
    test_longest();
    history_add(&history, line.text);
    line_set(&line, "");
    history_up(&history, &line);
    CHECK(line.size == LINE_BYTES && line.text[LINE_BYTES - 1] == 'z');
}

static void test_replace(void)
{
    static char full[LINE_BYTES + 1];

    put("one two three", 7);
    CHECK(line_replace(&line, 4, "\"2\"", 3) && is("one \"2\" three", 7));
    CHECK(line_replace(&line, 4, "longer", 6) && is("one longer three", 10));
    CHECK(line_replace(&line, 0, "", 0) && is(" three", 0));
    memset(full, 'x', LINE_BYTES);
    put(full, 3);
    CHECK(!line_replace(&line, 1, "abc", 3) && is(full, 3));
    full[1] = full[2] = 'y';
    CHECK(line_replace(&line, 1, "yy", 2) && is(full, 3));
}

void kernel_main(void)
{
    test_utf8();
    test_keys();
    test_replace();
    test_longest();
    test_visible();
    test_hidden();
    test_history();
    test_end();
}

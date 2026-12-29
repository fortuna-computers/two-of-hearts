/* TOML to values and back, with the comments. test/pc/database-text.py compares it with Python's. */
#include "resolver/toml.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>

#include "kernel.h"
#include "log.h"
#include "resolver/db-memory.h"
#include "test.h"

#define KEEP_FREE (1024 * 1024)
#define MB (1024 * 1024)
#define COUNT(array) (sizeof (array) / sizeof (array)[0])

static Error read_error(const char *toml, size_t size, int *line)
{
    Node *root;
    Error e = toml_read(toml, size, KEEP_FREE, &root, line);

    CHECK((e == OK) == (root != NULL));
    node_free(root);
    return e;
}

static bool refused(const char *toml, int expected_line)
{
    int line;
    bool as_expected = read_error(toml, strlen(toml), &line) == ERROR_BAD_TEXT && line == expected_line;

    if (!as_expected)
        test_print(toml);
    return as_expected;
}

static bool accepted(const char *toml)
{
    int line;

    return read_error(toml, strlen(toml), &line) == OK && line == 0;
}

/* Read, and written again. */
static bool becomes(const char *toml, const char *expected)
{
    Node *root;
    char *text;
    size_t size;
    int line;

    if (toml_read(toml, strlen(toml), KEEP_FREE, &root, &line) != OK)
        return false;
    Error e = toml_write(root, &text, &size);
    bool same = e == OK && size == strlen(expected) && memcmp(text, expected, size) == 0;
    if (e == OK && !same) {
        test_print("found: ");
        for (size_t i = 0; i < size && i < 500; i++)
            test_print((char[]){ text[i], '\0' });
    }
    mem_free(text);
    node_free(root);
    return same;
}

/* What is written stays the same when it is read and written again. */
static bool becomes_and_stays(const char *toml, const char *expected)
{
    return becomes(toml, expected) && becomes(expected, expected);
}

/* The value of the key `a`. */
static bool text_is(const char *toml, const char *expected)
{
    Node *root;
    int line;
    bool same = toml_read(toml, strlen(toml), KEEP_FREE, &root, &line) == OK && root->count == 1 &&
                root->items[0]->type == DB_TEXT && strcmp(root->items[0]->text, expected) == 0;

    node_free(root);
    if (!same)
        test_print(toml);
    return same;
}

static bool int_is(const char *value, int64_t expected)
{
    char toml[100];
    Node *root;
    int line, size = snprintf(toml, sizeof toml, "a = %s", value);
    bool same = toml_read(toml, (size_t)size, KEEP_FREE, &root, &line) == OK &&
                root->items[0]->type == DB_INT && root->items[0]->integer == expected;

    node_free(root);
    return same;
}

static bool decimal_is(const char *value, double expected)
{
    char toml[100];
    Node *root;
    int line, size = snprintf(toml, sizeof toml, "a = %s", value);
    bool same = toml_read(toml, (size_t)size, KEEP_FREE, &root, &line) == OK &&
                root->items[0]->type == DB_DECIMAL && root->items[0]->decimal == expected &&
                signbit(root->items[0]->decimal) == signbit(expected);

    node_free(root);
    return same;
}

/* Each is a value, which isn't valid. */
static void check_refused_values(const char *const *values, size_t count)
{
    char toml[200];

    for (size_t i = 0; i < count; i++) {
        snprintf(toml, sizeof toml, "b = 1\na = %s\nc = 2\n", values[i]);
        CHECK(refused(toml, 2));
    }
}

/* ---- Reading ---- */

static void test_empty(void)
{
    CHECK(becomes("", "") && becomes(" \t\r\n\n ", "") && becomes("\xef\xbb\xbf", ""));
    CHECK(becomes("\xef\xbb\xbf" "a=1", "a = 1\n") && refused("a = 1\n\xef\xbb\xbf", 2));
    CHECK(becomes("a = 1\r\nb = 2\r\n", "a = 1\nb = 2\n"));
    CHECK(refused("a = 1\rb = 2", 1) && refused("a = 1\n\r", 2) && refused("# x\ry", 1));
}

static void test_keys(void)
{
    CHECK(becomes_and_stays("a-B_9 = 1\n1234 = 2\n\"\" = 3\n'q\"' = 4\n\"\\u00e9 x\" = 5\n\"a.b\" = 6",
                            "a-B_9 = 1\n1234 = 2\n\"\" = 3\n\"q\\\"\" = 4\n\"\xc3\xa9 x\" = 5\n"
                            "\"a.b\" = 6\n"));
    CHECK(becomes_and_stays("a . \"b\".'c'\t=1\na.d = 2\n3.14 = 5",
                            "[a]\nd = 2\n\n[a.b]\nc = 1\n\n[3]\n14 = 5\n"));
    static const char *const wrong[] = {
        "= 1", "a", "a =", "a = # x", "a. = 1", ".a = 1", "a..b = 1", "a b = 1", "\xc3\xa9 = 1", "a/b = 1",
        "\"a = 1", "\"\"\"a\"\"\" = 1", "'''a''' = 1", "\"\\u0000\" = 1", "a = 1 b = 2", "a = 1, b = 2",
        "a: 1", "a = b", "[a", "[a]]", "[[a]", "[ [a]]", "[[a] ]", "[]", "[[]]", "[a.]", "[.a]",
        "[a..b]", "[a] b = 1", "[a] [b]", "[a b]", "]",
    };
    for (size_t i = 0; i < COUNT(wrong); i++)
        CHECK(refused(wrong[i], 1));
    CHECK(refused("a\n= 1", 1) && refused("a =\n1", 1) && refused("[a\n]", 1));
}

static void test_texts(void)
{
    CHECK(text_is("a = \"\\b\\t\\n\\f\\r\\\"\\\\\\u00e9\\U0001F600 \t'#\"",
                  "\b\t\n\f\r\"\\\xc3\xa9\xf0\x9f\x98\x80 \t'#"));
    CHECK(text_is("a = 'C:\\new\\u00e9\"' # x", "C:\\new\\u00e9\""));
    CHECK(text_is("a = \"\"", "") && text_is("a = ''", ""));
    /* Several lines. */
    CHECK(text_is("a = \"\"\"\nRoses\nViolets\r\n\"\"\"", "Roses\nViolets\n"));
    CHECK(text_is("a = \"\"\"\r\n\nx\"\"\"", "\nx") && text_is("a = \"\"\"\"\"\"", ""));
    CHECK(text_is("a = \"\"\"\\\n   The quick \\  \n\n\n\t brown \\\r\n \r\n  fox.\\\n  \"\"\"",
                  "The quick brown fox."));
    CHECK(text_is("a = \"\"\"1 \" 2 \"\" 3 \"\"\\\" \\\"\"\"\"", "1 \" 2 \"\" 3 \"\"\" \""));
    CHECK(text_is("a = \"\"\"\"x\"\"\"\"\"", "\"x\"\"") && text_is("a = '''''x'''''", "''x''"));
    CHECK(text_is("a = '''\nx\\\n  \"\"\"y'''", "x\\\n  \"\"\"y"));

    static const char *const wrong[] = {
        "\"", "\"x", "'", "'x", "\"\\", "\"\\\"", "\"\\x41\"", "\"\\e\"", "\"\\/\"", "\"\\u12\"",
        "\"\\u12g4\"", "\"\\U0011ffff\"", "\"\\U1234567\"", "\"\\ud83d\\ude00\"", "\"\\u0000\"",
        "\"\x01\"", "\"\x7f\"", "'\x1f'", "'\x7f'", "\"\xff\"", "'\xc3'", "\"\xed\xa0\x80\"", "'a'b'",
        "\"\"\"\x01\"\"\"", "'''\x7f'''", "\"\"\"a \\ b\"\"\"", "'''a''''''", "\"\"\"a\"\"\"\"\"\"",
        "'a\nb'", "\"a\nb\"", "\"a\\\nb\"",
    };
    check_refused_values(wrong, COUNT(wrong));
    CHECK(refused("a = 1\nb = \"\"\"\n\nx", 2) && refused("a = \"\"\"\n\n\\q\"\"\"", 3));
    CHECK(refused("a = '''\n\rx'''", 2));
    int line;
    CHECK(read_error("a = 'x\0'", 9, &line) == ERROR_BAD_TEXT && line == 1);
}

static void test_numbers(void)
{
    CHECK(int_is("0", 0) && int_is("+0", 0) && int_is("-0", 0) && int_is("+99", 99) && int_is("-17", -17));
    CHECK(int_is("1_000", 1000) && int_is("5_349_221", 5349221) && int_is("1_2_3", 123));
    CHECK(int_is("0xDEAD_beef", 0xdeadbeef) && int_is("0o755", 0755) && int_is("0b1101_0110", 0xd6));
    CHECK(int_is("0x00", 0) && int_is("0x7fffffffffffffff", INT64_MAX));
    CHECK(int_is("9223372036854775807", INT64_MAX) && int_is("-9_223_372_036_854_775_808", INT64_MIN));

    CHECK(decimal_is("+1.0", 1) && decimal_is("3.1415", 3.1415) && decimal_is("-0.01", -0.01));
    CHECK(decimal_is("5e+22", 5e22) && decimal_is("1e06", 1e6) && decimal_is("-2E-2", -2e-2));
    CHECK(decimal_is("6.626e-34", 6.626e-34) && decimal_is("224_617.445_991_2e1_0", 224617.4459912e10));
    CHECK(decimal_is("-0.0", -0.0) && decimal_is("0e0", 0) && decimal_is("1.7976931348623157e308", DBL_MAX));
    CHECK(decimal_is("inf", INFINITY) && decimal_is("+inf", INFINITY) && decimal_is("-inf", -INFINITY));
    CHECK(becomes_and_stays("a = nan\nb = -nan\nc = +nan\nd = inf\ne = -inf\nf = 1e3\ng = 0.1",
                            "a = nan\nb = nan\nc = nan\nd = inf\ne = -inf\nf = 1000.0\ng = 0.1\n"));

    static const char *const wrong[] = {
        "01", "-01", "+", "-", "1_", "_1", "1__0", "0_1", "0x", "0x_1", "0x1_", "0xg", "0X1", "0o8", "0b2",
        "+0x1", "-0b1", "1.", ".5", "1._5", "1_.5", "1.5_", "1.e1", "1e", "1e+", "1e_1", "1e1_", "03.14",
        "0x1.5", "Inf", "NaN", "infinity", "+-1", "1 2", "9223372036854775808", "-9223372036854775809",
        "0x8000000000000000", "1e999", "-1e999", "True", "truee", "null", "tru",
    };
    check_refused_values(wrong, COUNT(wrong));
}

static void test_dates(void)
{
    static const char *const right[] = {
        "1979-05-27T07:32:00Z", "1979-05-27t00:32:00.999999-07:00", "1979-05-27 07:32:00z",
        "1979-05-27T07:32:00", "1979-05-27 00:32:00.5", "1979-05-27", "07:32:00", "23:59:59.123456789",
        "2000-02-29", "2024-02-29", "2023-04-30", "1979-12-31T00:00:00+23:59",
    };
    static const char *const wrong[] = {
        "1979-13-01", "1979-00-01", "1979-01-32", "1979-01-00", "2023-02-29", "1900-02-29", "2023-04-31",
        "1979-1-01", "1979-01-1", "79-01-01", "1979-05-27T", "1979-05-27T07:32", "1979-05-27T24:00:00",
        "1979-05-27T07:60:00", "1979-05-27T07:32:60", "1979-05-27T07:32:00.", "1979-05-27T07:32:00+24:00",
        "1979-05-27T07:32:00+07", "1979-05-27  07:32:00", "1979-05-27 7:32:00", "07:32", "7:32:00",
        "24:00:00", "07:32:00Z", "07:32:00+01:00", "1979-05-27x", "19790-05-27",
    };
    char toml[100];

    for (size_t i = 0; i < COUNT(right); i++) {
        snprintf(toml, sizeof toml, "a = %s # x", right[i]);
        CHECK(text_is(toml, right[i]));
    }
    check_refused_values(wrong, COUNT(wrong));
    CHECK(becomes("a = 1979-05-27 \nb = [07:32:00,1979-05-27]",
                  "a = \"1979-05-27\"\nb = [\"07:32:00\", \"1979-05-27\"]\n"));
}

static void test_inline(void)
{
    CHECK(becomes_and_stays("a = [ 1,2 , 'x' ]\nb=[]\nc = [ [ 1, 2, ], [\"a\"] ]\nd = [\n]\n"
                            "e = [\n  1,\r\n\n  2\n  ,\n]\nf = [true, 1.5, {}]",
                            "a = [1, 2, \"x\"]\nb = []\nc = [[1, 2], [\"a\"]]\nd = []\ne = [1, 2]\n"
                            "f = [true, 1.5, {}]\n"));
    CHECK(becomes_and_stays("a = [1, {x = 1, y.z = 2, y.w = [ {} ], \"q r\" = '''\nl\n'''}]",
                            "a = [1, { x = 1, y = { z = 2, w = [{}] }, \"q r\" = \"l\\n\" }]\n"));
    CHECK(becomes_and_stays("a = {}\nb = { c = 1 }\nd = [{e = 1}, {}]",
                            "[a]\n\n[b]\nc = 1\n\n[[d]]\ne = 1\n\n[[d]]\n"));
    static const char *const wrong[] = {
        "[", "[1", "[1,", "[,]", "[,1]", "[1,,2]", "[1 2]", "[1}", "]", "{", "{a}", "{a=}", "{a=1", "{a=1,}",
        "{,}", "{a=1 b=2}", "{a=1,,b=2}", "{a=1]", "{\"a\":1}", "{a=1,a=2}", "{a=1,a.b=2}", "{a.b=1,a.b=2}",
        "{a.b=1,a=2}", "{a={},a.b=1}", "{a=[],a.b=1}", "{a={b=1},a.c=1}", "{a=1} x", "[1] x", "{ # x\n}",
        "{\na=1}", "{a=1\n}", "{a=1,\nb=2}",
    };
    for (size_t i = 0; i < COUNT(wrong); i++) {
        char toml[200];
        int line;

        snprintf(toml, sizeof toml, "b = 1\na = %s", wrong[i]);
        CHECK(read_error(toml, strlen(toml), &line) == ERROR_BAD_TEXT && line == 2);
    }
    CHECK(refused("a = [\n1,\n2\n3]", 4) && refused("a = [\n1,\n{b=1,\n}]", 3));
    CHECK(refused("a = [\n1,\n{b=1, b=2}]", 3) && refused("a = [ # x\n# y\n", 3));
}

/* What may define a table, and what may still be added to it. */
static void test_definitions(void)
{
    static const char *const right[] = {
        "[a.b]\n[a]", "[a.b.c]\n[a]\nx = 1\n[a.b]", "[a]\n[a.b]\n[a.c]", "a.b = 1\na.c = 2",
        "a.b.c = 1\na.d = 2\na.b.e = 3", "a.b.c = 1\n[a.x]\n[a.b.y]", "[a]\nb.c = 1\nb.d = 2\n[a.b.e]",
        "[[a]]\n[[a]]\n[a.b]\n[[a]]\n[a.b]", "[[a]]\n[[a.b]]\n[[a.b]]\n[a.b.c]", "[[a.b]]\n[a]\nc = 1",
        "[a.b.c]\n[a]\nb.x = 1", "[a.b]\n[c]\n[a]", "[a]\na = 1\n[b]\na = 2", "[[a]]\nx = 1\n[[a]]\nx = 2",
        "[a]\nb = {x = 1}\n[a.c]",
    };
    static const char *const wrong[] = {
        /* Twice. */
        "a = 1\na = 2", "a = 1\n\"\\u0061\" = 2", "[a]\n[a]", "[a.b]\n[a.b]", "a = 1\n[a]", "a = 1\n[[a]]",
        "a = 1\n[a.b]", "a = 1\na.b = 2", "a.b = 1\na = 2", "a.b = 1\na.b.c = 2", "a.b = 1\na.b = 2",
        /* [a] and [[a]]. */
        "[a]\n[[a]]", "[[a]]\n[a]", "[a.b]\n[[a]]", "[[a.b]]\n[[a]]", "[[a.b]]\n[a.b]",
        /* What was written inline is complete. */
        "a = {}\n[a]", "a = {}\n[a.b]", "a = {}\na.b = 1", "a = {b = {}}\n[a.b.c]", "a = {b.c = 1}\na.b.d = 2",
        "a = []\n[[a]]", "a = [{}]\n[[a]]", "a = [{}]\n[a.b]", "a = [{b = 1}]\na.c = 1", "a = {}\n[[a]]",
        "a.b = {}\na.b.c = 1", "a.b = {}\n[a.b.c]",
        /* Dotted keys and headers. */
        "a.b = 1\n[a]", "a.b.c = 1\n[a.b]", "a.b = 1\n[[a]]", "a.b.c = 1\n[[a.b]]",
    };
    static const char *const wrong_third[] = {
        "[a.b]\n[a]\nb = 1", "[a.b]\n[a]\nb.c = 1", "[[a.b]]\n[a]\nb = 1", "[[a.b]]\n[a]\nb.c = 1",
        "[a]\nb.c = 1\n[a.b]", "[a]\nb.c = 1\n[[a.b]]", "[a.b]\n[a]\n[a]", "[[a]]\n[a.b]\n[a.b]",
        "[a]\nb = 1\n[a.b]", "[[a]]\nb = 1\nb = 2", "[a.b.c]\n[a]\nb.c.d = 1",
        /* Once a dotted key uses it, no header can define it. */
        "[a.b.c]\n[a]\nb.x = 1\n[a.b]",
    };

    for (size_t i = 0; i < COUNT(right); i++)
        CHECK(accepted(right[i]));
    for (size_t i = 0; i < COUNT(wrong); i++)
        CHECK(refused(wrong[i], 2));
    for (size_t i = 0; i < COUNT(wrong_third); i++)
        CHECK(refused(wrong_third[i], i + 1 < COUNT(wrong_third) ? 3 : 4));
}

/* ---- Comments and layout ---- */

static bool comment_is(const char *toml, const char *key, const char *expected)
{
    Node *root;
    char comment[200];
    int line;

    if (toml_read(toml, strlen(toml), KEEP_FREE, &root, &line) != OK)
        return false;
    MemoryDatabase *db = db_memory_create(root);
    bool same = db_memory_get_comment(db, key, comment, sizeof comment, NULL) == OK &&
                strcmp(comment, expected) == 0;
    if (!same) {
        test_print(key);
        test_print(comment);
    }
    db_memory_free(db);
    return same;
}

static void test_comments(void)
{
    static const char toml[] =
        "#first\n"
        "\n"
        "  #  second\r\n"
        "#\n"
        "a = 1 # third\n"
        "none = 2\n"
        "b.c = 3 # of c\n"
        "l = [ # one\n"
        "  # two\n"
        "  1, #three\n"
        "  [2, # four\n"
        "  ] # five\n"
        "] # six\n"
        "i = [ # in i\n"
        "  1, { x = [ # in x\n"
        "    1 ], y = [[ # in y\n"
        "    ]] } # in i too\n"
        "]\n"
        "# of the part\n"
        "[p.q] # and its line\n"
        "k = 1\n"
        "# of the item\n"
        "[[p.r]]\n"
        "[[p.r]] # of another\n"
        "z = 1\n"
        "# at\n"
        "\n"
        "# the end";

    CHECK(comment_is(toml, "a", "first\n second\n\nthird"));
    CHECK(comment_is(toml, "none", "") && comment_is(toml, "b", "") && comment_is(toml, "b/c", "of c"));
    CHECK(comment_is(toml, "l", "one\ntwo\nthree\nfour\nfive\nsix") && comment_is(toml, "l/1", ""));
    CHECK(comment_is(toml, "i", "in i\nin i too") && comment_is(toml, "i/1/x", "in x"));
    CHECK(comment_is(toml, "i/1/y", "in y"));
    CHECK(comment_is(toml, "p", "") && comment_is(toml, "p/q", "of the part\nand its line"));
    CHECK(comment_is(toml, "p/r", "") && comment_is(toml, "p/r/0", "of the item"));
    CHECK(comment_is(toml, "p/r/1", "of another") && comment_is(toml, "", "at\nthe end"));
    CHECK(comment_is("# only", "", "only") && comment_is("a = 1\n# x", "", "x"));
    CHECK(refused("a = 1\n# x\x01", 2) && refused("# \x7f", 1) && refused("# \xff", 1));

    CHECK(becomes_and_stays(toml,
        "# first\n#  second\n#\n# third\na = 1\nnone = 2\n"
        "# one\n# two\n# three\n# four\n# five\n# six\nl = [1, [2]]\n"
        "# in i\n# in i too\n# in x\n# in y\ni = [1, { x = [1], y = [[]] }]\n"
        "\n[b]\n# of c\nc = 3\n"
        "\n# of the part\n# and its line\n[p.q]\nk = 1\n"
        "\n# of the item\n[[p.r]]\n"
        "\n# of another\n[[p.r]]\nz = 1\n"
        "# at\n# the end\n"));
    /* An inline value that gets lines of its own keeps the comments in it. */
    CHECK(becomes_and_stays("# t\na = { b = [ # x\n1] }", "# t\n[a]\n# x\nb = [1]\n"));
    /* The list of [[a]] has no line: its comment goes to the first item. */
    CHECK(becomes_and_stays("a = [ # x\n{b = 1}, {}]", "# x\n[[a]]\nb = 1\n\n[[a]]\n"));
    CHECK(becomes("#", "#\n") && becomes("#\na = 1", "#\na = 1\n"));
}

static void test_layout(void)
{
    static const char settings[] =
        "# How it looks.\n"
        "theme = \"dark\"\n"
        "size = 1.5\n"
        "\n"
        "# The window,\n"
        "#\n"
        "# when it opens.\n"
        "[window]\n"
        "# In pixels.\n"
        "width = 640\n"
        "colors = [\"red\", \"blue\"]\n"
        "\n"
        "[window.border]\n"
        "shown = false\n"
        "\n"
        "# The first.\n"
        "[[players]]\n"
        "name = \"Ana \\\"A\\\" \xc3\xa9\"\n"
        "\n"
        "[players.score]\n"
        "best = -12\n"
        "\n"
        "[[players]]\n"
        "\n"
        "[deep.\"with space\".x]\n"
        "last = \"\"\n"
        "# That is all.\n";

    CHECK(becomes(settings, settings));
    /* Simple values go before the parts. */
    CHECK(becomes_and_stays("a.x = 1\nb = 2\n[c.d]\n[c]\ne = 3",
                            "b = 2\n\n[a]\nx = 1\n\n[c]\ne = 3\n\n[c.d]\n"));
    /* A header only where it says something. */
    CHECK(becomes_and_stays("[a]\n[a.b]\n[a.b.c]\n[d]", "[a.b.c]\n\n[d]\n"));
    CHECK(becomes_and_stays("[a] # x\n[a.b]", "# x\n[a]\n\n[a.b]\n"));
    CHECK(becomes_and_stays("[[a.b]]\n[[a.b.c]]\n[[a.b]]", "[[a.b]]\n\n[[a.b.c]]\n\n[[a.b]]\n"));

    /* Long texts, from 60 characters. */
#define TEN "123456789\xc3\xa9"
    CHECK(becomes_and_stays("a = \"" TEN TEN TEN TEN TEN "12345678\\n\"",
                            "a = \"" TEN TEN TEN TEN TEN "12345678\\n\"\n"));
    CHECK(becomes_and_stays("a = \"" TEN TEN TEN TEN TEN "123456789\\n\"",
                            "a = \"\"\"\n" TEN TEN TEN TEN TEN "123456789\n\"\"\"\n"));
    CHECK(becomes_and_stays("a = \"" TEN TEN TEN TEN TEN TEN "\"",
                            "a = \"" TEN TEN TEN TEN TEN TEN "\"\n"));
    CHECK(becomes_and_stays("a = '''\n\n" TEN TEN TEN TEN TEN TEN "\n\t\"1\" \"\"2 \"\"\"3 \\ \"\"\"\"'''",
                            "a = \"\"\"\n\n" TEN TEN TEN TEN TEN TEN
                            "\n\t\"1\" \"\"2 \"\"\\\"3 \\\\ \"\"\\\"\\\"\"\"\"\n"));
    CHECK(becomes_and_stays("a = \"" TEN TEN TEN TEN TEN TEN "\\r\\n\\u0001\\u007f\\b\"",
                            "a = \"\"\"\n" TEN TEN TEN TEN TEN TEN "\\r\n\\u0001\\u007f\\b\"\"\"\n"));
    CHECK(becomes_and_stays("a = [\"" TEN TEN TEN TEN TEN TEN "\\n\"]",
                            "a = [\"" TEN TEN TEN TEN TEN TEN "\\n\"]\n"));
    CHECK(becomes("a = \"\\u007f\\u001f\\t\"", "a = \"\\u007f\\u001f\\t\"\n"));
}

static void test_not_written(void)
{
    Node *root = node_create(NULL, DB_LIST), *item = node_create(NULL, DB_NULL);
    char *text;
    size_t size;

    CHECK(toml_write(root, &text, &size) == ERROR_NOT_SUPPORTED && !text && size == 0);
    root->type = DB_OBJECT;
    CHECK(toml_write(root, &text, &size) == OK && text && size == 0);
    mem_free(text);
    item->name = node_text(NULL, "a", 1);
    CHECK(node_add(NULL, root, item));
    CHECK(toml_write(root, &text, &size) == ERROR_NOT_SUPPORTED && !text);
    item->type = DB_LIST;
    CHECK(node_add(NULL, item, node_create(NULL, DB_NULL)));
    CHECK(toml_write(root, &text, &size) == ERROR_NOT_SUPPORTED && !text);
    node_free(root);
}

/* ---- Limits ---- */

/* `levels` names in a header, and in it `lists` lists, one inside the other. */
static bool nested(int levels, int lists)
{
    char toml[500] = "[a";
    int line;

    for (int i = 1; i < levels; i++)
        strcat(toml, ".a");
    strcat(toml, "]\na = ");
    for (int i = 0; i < lists; i++)
        strcat(toml, "[");
    for (int i = 0; i < lists; i++)
        strcat(toml, "]");
    Error e = read_error(toml, strlen(toml), &line);
    CHECK(e == OK || (e == ERROR_BAD_TEXT && line == (levels > DB_LEVELS ? 1 : 2)));
    return e == OK;
}

/* Nearly 1 MB, in the form of a file of settings: 200 parts of 100 keys. */
static size_t make_large(char *toml)
{
    size_t size = 0;

    for (int part = 0; part < 200; part++) {
        size += (size_t)sprintf(toml + size, "\n# Of the part.\n[part-%d]\n", part);
        for (int i = 0; i < 25; i++)
            size += (size_t)sprintf(toml + size,
                                    "number-%d = %d\ndecimal-%d = %d.25\n# Explained.\n"
                                    "text-%d = \"some text that is a good deal longer than all of the others, as "
                                    "a path or a sentence for people to read would be, %d\"\n"
                                    "list-%d = [1, 2, %d, true]\n", i, i * part, i, i, i, i, i, i);
    }
    return size;
}

static void test_large(char *toml)
{
    size_t size = make_large(toml), written_size, before = mem_free_size();
    char *written;
    Node *root;
    int line;

    CHECK(size > MB * 9 / 10 && size <= MB);
    uint64_t begin = time_now_us();
    CHECK(toml_read(toml, size, KEEP_FREE, &root, &line) == OK && root->count == 200);
    uint64_t read = time_now_us();
    size_t taken = before - mem_free_size();
    CHECK(toml_write(root, &written, &written_size) == OK);
    uint64_t wrote = time_now_us();
    CHECK(written_size == size - 1 && memcmp(written, toml + 1, written_size) == 0);
    log_info("test", "TOML of %u KB: read in %u ms, %u KB of memory, written in %u ms",
             (unsigned)(size / 1024), (unsigned)((read - begin) / 1000), (unsigned)(taken / 1024),
             (unsigned)((wrote - read) / 1000));
    mem_free(written);
    node_free(root);

    /* Not enough memory: at the start, and in the middle. */
    CHECK(toml_read("", 0, SIZE_MAX, &root, &line) == ERROR_NO_MEMORY && !root && line == 0);
    before = mem_free_size();
    for (size_t part = 1; part < 8; part++)
        CHECK(toml_read(toml, size, before - part * taken / 10, &root, &line) == ERROR_NO_MEMORY &&
              !root && line == 0);
    CHECK(mem_free_size() + 1024 > before);
}

static void test_limits(void)
{
    char *toml = malloc(MB + 1);
    char *written;
    size_t size, written_size;
    Node *root;
    int line;

    /* The root is at level 0. */
    CHECK(nested(DB_LEVELS - 1, 1) && !nested(DB_LEVELS, 1) && !nested(DB_LEVELS + 1, 1));
    CHECK(nested(1, DB_LEVELS - 1) && !nested(1, DB_LEVELS));

    memset(toml, ' ', MB + 1);
    CHECK(read_error(toml, MB, &line) == OK);
    CHECK(read_error(toml, MB + 1, &line) == ERROR_FILE_TOO_BIG && line == 0);

    /* Only comments, all of one key; and only items, each with its origin. */
    for (size = 0; size < MB / 4; size += 2)
        memcpy(toml + size, "#\n", 2);
    CHECK(toml_read(toml, size, KEEP_FREE, &root, &line) == OK && strlen(root->comment) == size / 2 - 1);
    node_free(root);
    for (size = 0; size < MB / 16; size += 6)
        memcpy(toml + size, "[[a]]\n", 6);
    CHECK(toml_read(toml, size, KEEP_FREE, &root, &line) == OK && root->items[0]->count == size / 6);
    node_free(root);

    /* Written, each quote takes two bytes. One text, since so many items don't fit in the Nano. */
    size = (size_t)sprintf(toml, "a='");
    memset(toml + size, '"', 600 * 1024);
    size += 600 * 1024;
    toml[size++] = '\'';
    CHECK(toml_read(toml, size, KEEP_FREE, &root, &line) == OK);
    CHECK(toml_write(root, &written, &written_size) == ERROR_FILE_TOO_BIG && !written);
    node_free(root);

    test_large(toml);
    free(toml);
}

void kernel_main(void)
{
    test_empty();
    test_keys();
    test_texts();
    test_numbers();
    test_dates();
    test_inline();
    test_definitions();
    test_comments();
    test_layout();
    test_not_written();
    test_limits();
    test_end();
}

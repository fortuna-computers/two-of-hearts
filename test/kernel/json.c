/* JSON to values and back. test/pc/database-text.py compares it with Python's. */
#include "resolver/json.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>

#include "kernel.h"
#include "log.h"
#include "test.h"

#define KEEP_FREE (1024 * 1024)
#define MB (1024 * 1024)

static Error read_error(const char *json, size_t size, int *line)
{
    Node *root;
    Error e = json_read(json, size, KEEP_FREE, &root, line);

    CHECK((e == OK) == (root != NULL));
    node_free(root);
    return e;
}

static bool refused(const char *json, int expected_line)
{
    int line;

    return read_error(json, strlen(json), &line) == ERROR_BAD_TEXT && line == expected_line;
}

static bool accepted(const char *json)
{
    int line;

    return read_error(json, strlen(json), &line) == OK && line == 0;
}

/* Read, and written again. */
static bool becomes(const char *json, const char *expected)
{
    Node *root;
    char *text;
    size_t size;
    int line;

    if (json_read(json, strlen(json), KEEP_FREE, &root, &line) != OK)
        return false;
    Error e = json_write(root, &text, &size);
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

static void test_layout(void)
{
    static const char all[] = "{\n"
        "  \"a\": [\n"
        "    1,\n"
        "    {\n"
        "      \"b\": null\n"
        "    },\n"
        "    []\n"
        "  ],\n"
        "  \"\": {},\n"
        "  \"c\": true,\n"
        "  \"d\": false\n"
        "}\n";

    CHECK(becomes(all, all));
    CHECK(becomes("{\"a\":[1,{\"b\":null},[ ]],\"\":{ },\r\n\t\"c\":true,\"d\":false}  ", all));
    CHECK(becomes("", "{}\n") && becomes(" \r\n\t ", "{}\n") && becomes("\xef\xbb\xbf", "{}\n"));
    CHECK(becomes("\xef\xbb\xbf[1]", "[\n  1\n]\n"));
    CHECK(becomes("5", "5\n") && becomes(" \"x\" ", "\"x\"\n") && becomes("null", "null\n"));
}

static void test_texts(void)
{
    CHECK(becomes("\"\\\"\\\\\\/\\b\\f\\n\\r\\t\\u0001\\u001F\"",
                  "\"\\\"\\\\/\\b\\f\\n\\r\\t\\u0001\\u001f\"\n"));
    CHECK(becomes("\"\\u00e9\\u20AC\\ud83d\\ude00 \x7f\"",
                  "\"\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80 \x7f\"\n"));
    CHECK(becomes("{\"\\u0061/~\": 1}", "{\n  \"a/~\": 1\n}\n"));
    static const char *const wrong[] = {
        "\"", "\"a", "\"\\", "\"\\\"", "\"\\x\"", "\"\\u12\"", "\"\\u12g4\"", "\"\\u0000\"",
        "\"\\ud83d\"", "\"\\ud83d\\n\"", "\"\\ud83dx\"", "\"\\ud83d\\ud83d\"", "\"\\ude00\"",
        "\"\t\"", "\"\n\"", "\"\xff\"", "\"\xc3\"", "\"\xed\xa0\x80\"", "'a'", "\"a\"b",
    };
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(refused(wrong[i], 1));
    int line;
    CHECK(read_error("\"a\0b\"", 5, &line) == ERROR_BAD_TEXT && line == 1);
    CHECK(read_error("[1]\0", 4, &line) == ERROR_BAD_TEXT && line == 1);
}

static bool int_is(const char *json, int64_t expected)
{
    Node *root;
    int line;
    bool same = json_read(json, strlen(json), KEEP_FREE, &root, &line) == OK &&
                root->type == DB_INT && root->integer == expected;

    node_free(root);
    return same;
}

/* Also when its text comes from json_write. */
static bool decimal_is(const char *json, double expected)
{
    Node *root, *again;
    char *text;
    size_t size;
    int line;

    if (json_read(json, strlen(json), KEEP_FREE, &root, &line) != OK)
        return false;
    bool same = root->type == DB_DECIMAL && root->decimal == expected &&
                signbit(root->decimal) == signbit(expected) &&
                json_write(root, &text, &size) == OK;
    if (same) {
        same = json_read(text, size, KEEP_FREE, &again, &line) == OK && again->type == DB_DECIMAL &&
               again->decimal == expected && signbit(again->decimal) == signbit(expected);
        node_free(again);
        mem_free(text);
    }
    node_free(root);
    return same;
}

static void test_numbers(void)
{
    static const char *const wrong[] = {
        "01", "-", "+1", "1.", ".5", "1e", "1e+", "-a", "0x1", "1_0", "NaN", "Infinity", "1e400",
        "-1e400", "9223372036854775808", "-9223372036854775809", "99999999999999999999999999",
    };

    CHECK(int_is("0", 0) && int_is("-0", 0) && int_is("-17", -17));
    CHECK(int_is("9223372036854775807", INT64_MAX) && int_is("-9223372036854775808", INT64_MIN));
    CHECK(becomes("-9223372036854775808", "-9223372036854775808\n"));
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(refused(wrong[i], 1));

    /* The hard ones: the C library must be exact in both directions. */
    /* The text of the first isn't the same on both platforms: the Nano's library writes fewer digits. */
    CHECK(decimal_is("5e-324", 0x1p-1074) && decimal_is("1.7976931348623157e308", DBL_MAX));
    CHECK(decimal_is("0.1", 0x1.999999999999ap-4));
    CHECK(decimal_is("2.2250738585072011e-308", 0x0.fffffffffffffp-1022));
    CHECK(decimal_is("2.2250738585072014e-308", DBL_MIN));
    CHECK(decimal_is("9007199254740993.0", 0x1p53) && decimal_is("0.30000000000000004", 0.1 + 0.2));
    CHECK(decimal_is("-0.0", -0.0) && decimal_is("1e-400", 0.0) && decimal_is("1E+2", 100.0));
    /* Longer than the copy on the stack. */
    CHECK(decimal_is("0.10000000000000000000000000000000000000000000000000000000000000000000000001",
                     0.1));
    CHECK(becomes("0.1", "0.1\n") && becomes("1.0", "1.0\n") && becomes("-0.0", "-0.0\n"));
    CHECK(becomes("1e100", "1e+100\n") && becomes("0.30000000000000004", "0.30000000000000004\n"));
    CHECK(becomes("1.7976931348623157e308", "1.7976931348623157e+308\n"));
    CHECK(becomes("123456789012345678.0", "1.2345678901234568e+17\n"));
}

static void test_refused(void)
{
    static const char *const wrong[] = {
        "[", "]", "{", "[1", "[1,", "[1,]", "[,1]", "[1 2]", "[1}", "{\"a\"}", "{\"a\":}",
        "{\"a\":1,}", "{,}", "{a:1}", "{1:1}", "{\"a\" 1}", "{\"a\":1 \"b\":2}", "{\"a\":1]",
        "1 2", "{} {}", "tru", "truee", "True", "nul", "// x\n1", "[1] /* x */", ",",
        "{\"a\": 1, \"a\": 2}", "{\"a\": 1, \"\\u0061\": 2}", "\xef\xbb",
    };

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(refused(wrong[i], 1));
    CHECK(refused("x\n[1]\n", 1) && refused("[1,\n2\n3]", 3) && refused("[1,\r\n2,\r\nx]", 3));
    CHECK(refused("{\r\n\"a\": 1,\r\n\"b\": 2,\r\n\"a\": 3\r\n}\r\n", 4));
    CHECK(refused("[\n\"abc\n\"]", 2) && refused("[\n\"\\\n\"]", 2) && refused("[\n1,\n2\n", 4));
    CHECK(refused("[\n1\n]\nx", 4));
}

/* `levels` lists, one inside the other, the innermost with a 1. */
static bool nested(int levels, bool inside)
{
    char json[2 * DB_LEVELS + 8];
    int line;

    memset(json, '[', (size_t)levels);
    json[levels] = '1';
    memset(json + levels + inside, ']', (size_t)levels);
    return read_error(json, (size_t)(2 * levels + inside), &line) == OK;
}

static void test_limits(void)
{
    static const size_t count = 5000;
    char *text = malloc(MB + 1), *written;
    size_t size = 0, written_size;
    Node *root;
    int line;

    /* The root is at level 0. */
    CHECK(nested(DB_LEVELS + 1, false) && nested(DB_LEVELS, true));
    CHECK(!nested(DB_LEVELS + 2, false) && !nested(DB_LEVELS + 1, true));

    memset(text, ' ', MB + 1);
    CHECK(read_error(text, MB, &line) == OK);
    CHECK(read_error(text, MB + 1, &line) == ERROR_FILE_TOO_BIG && line == 0);

    /* A large object, with a name twice only at the end. */
    text[size++] = '{';
    for (size_t i = 0; i < count; i++)
        size += (size_t)sprintf(text + size, "\"key %zu\": %zu,\n", i, i);
    size_t end = size;
    size += (size_t)sprintf(text + size, "\"last\": 1}");
    uint64_t begin = time_now_us();
    CHECK(json_read(text, size, KEEP_FREE, &root, &line) == OK && root->count == count + 1);
    uint64_t read = time_now_us();
    CHECK(node_find(root, "key 4999") == 4999 && node_find(root, "key 5000") == count + 1);
    CHECK(json_write(root, &written, &written_size) == OK && written_size > size);
    log_info("test", "JSON of %u KB: read in %u us, written in %u us", (unsigned)(size / 1024),
             (unsigned)(read - begin), (unsigned)(time_now_us() - read));
    mem_free(written);
    node_free(root);
    size = end + (size_t)sprintf(text + end, "\"key 17\": 1}");
    CHECK(read_error(text, size, &line) == ERROR_BAD_TEXT && line == (int)count + 1);

    /* Written, a list of short items takes more than the text it came from. */
    text[0] = '[';
    for (size = 1; size < 600 * 1024; size += 2)
        memcpy(text + size, "1,", 2);
    memcpy(text + size, "1]", 2);
    CHECK(json_read(text, size + 2, KEEP_FREE, &root, &line) == OK);
    CHECK(json_write(root, &written, &written_size) == ERROR_FILE_TOO_BIG && !written);
    node_free(root);

    /* Not enough memory: at the start, and in the middle. */
    CHECK(json_read("[]", 2, SIZE_MAX, &root, &line) == ERROR_NO_MEMORY && !root && line == 0);
    size_t before = mem_free_size();
    for (int i = 1; i < 10; i++)
        CHECK(json_read(text, size + 2, before - (size_t)i * 200 * 1024, &root, &line)
              == ERROR_NO_MEMORY && !root);
    CHECK(mem_free_size() + 1024 > before);
    free(text);
}

static void test_not_written(void)
{
    Node *list = node_create(NULL, DB_LIST), *item = node_create(NULL, DB_DECIMAL);
    char *text;
    size_t size;

    CHECK(node_add(NULL, list, item));
    item->decimal = INFINITY;
    CHECK(json_write(list, &text, &size) == ERROR_NOT_SUPPORTED && !text);
    item->decimal = NAN;
    CHECK(json_write(list, &text, &size) == ERROR_NOT_SUPPORTED);
    item->decimal = 1;
    item->comment = node_text(NULL, "not in JSON", 11);
    CHECK(json_write(list, &text, &size) == OK && size == 10 && memcmp(text, "[\n  1.0\n]\n", 10) == 0);
    mem_free(text);
    node_free(list);
}

void kernel_main(void)
{
    CHECK(accepted("{\"a\": {\"a\": [{\"a\": 1}, {\"a\": 1}]}}")); /* each is in another object */
    test_layout();
    test_texts();
    test_numbers();
    test_refused();
    test_limits();
    test_not_written();
    test_end();
}

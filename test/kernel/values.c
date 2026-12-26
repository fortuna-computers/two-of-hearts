/* Values: from memory to text and back, for every type, and their limits. */
#include "value.h"

#include "test.h"

#define SECOND 1000000ull

static const char *const colors[] = { "red", "green", "blue", NULL };

static Value row_of(ValueType type)
{
    return (Value){ .name = "value", .type = type, .names = type == VALUE_NAMED ? colors : NULL };
}

/* What a value in memory is as text. */
static bool reads_as(ValueType type, const void *where, const char *expected)
{
    Value row = row_of(type);
    ValueData data;
    char text[VALUE_TEXT_SIZE];

    value_read(&row, where, &data);
    value_to_text(&row, &data, text, sizeof text);
    if (strcmp(text, expected) == 0)
        return true;
    test_print("found: ");
    test_print(text);
    test_print("\n");
    return false;
}

static bool refused(ValueType type, const char *text)
{
    Value row = row_of(type);
    ValueData data;

    return value_from_text(&row, text, &data) == ERROR_BAD_REQUEST;
}

/* Text to memory, then back to the same text. */
#define GOES_AND_COMES(value_type, c_type, text)                         \
    do {                                                                 \
        Value row = row_of(value_type);                                  \
        ValueData data;                                                  \
        c_type memory[2];                                                \
        memset(memory, 0x55, sizeof memory);                             \
        unsigned char after[sizeof(c_type)];                             \
        memcpy(after, &memory[1], sizeof after);                         \
        CHECK(value_from_text(&row, text, &data) == OK);                 \
        CHECK(value_allowed(&row, &data));                               \
        value_write(&row, &memory[0], &data);                            \
        CHECK(reads_as(value_type, &memory[0], text));                   \
        CHECK(memcmp(&memory[1], after, sizeof after) == 0);            \
    } while (0)

static void test_numbers(void)
{
    GOES_AND_COMES(VALUE_INT, int, "-2147483648");
    GOES_AND_COMES(VALUE_INT, int, "2147483647");
    GOES_AND_COMES(VALUE_UNSIGNED, unsigned, "0");
    GOES_AND_COMES(VALUE_UNSIGNED, unsigned, "4294967295");
    GOES_AND_COMES(VALUE_UNSIGNED16, uint16_t, "0");
    GOES_AND_COMES(VALUE_UNSIGNED16, uint16_t, "65535");
    GOES_AND_COMES(VALUE_INT64, int64_t, "-9223372036854775808");
    GOES_AND_COMES(VALUE_INT64, int64_t, "9223372036854775807");
    GOES_AND_COMES(VALUE_UNSIGNED64, uint64_t, "0");
    GOES_AND_COMES(VALUE_UNSIGNED64, uint64_t, "18446744073709551615");

    CHECK(refused(VALUE_INT, "-2147483649") && refused(VALUE_INT, "2147483648"));
    CHECK(refused(VALUE_UNSIGNED, "4294967296"));
    CHECK(refused(VALUE_UNSIGNED16, "65536"));
    CHECK(refused(VALUE_INT64, "-9223372036854775809"));
    CHECK(refused(VALUE_INT64, "9223372036854775808"));
    CHECK(refused(VALUE_UNSIGNED64, "18446744073709551616"));

    static const char *const wrong[] = { "", " ", "4x", "4 ", " 4", "+4", "-", "--4", "0x10", "4.0",
                                         "four" };
    static const ValueType types[] = { VALUE_INT, VALUE_UNSIGNED, VALUE_UNSIGNED16, VALUE_INT64,
                                       VALUE_UNSIGNED64 };
    for (size_t t = 0; t < sizeof types / sizeof types[0]; t++)
        for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
            CHECK(refused(types[t], wrong[i]));
    CHECK(refused(VALUE_UNSIGNED, "-1") && refused(VALUE_UNSIGNED16, "-1"));
    CHECK(refused(VALUE_UNSIGNED64, "-1") && refused(VALUE_UNSIGNED64, "-0"));
}

static void test_names(void)
{
    Value row = row_of(VALUE_BOOL);
    ValueData data;
    int outside = 3;

    GOES_AND_COMES(VALUE_BOOL, bool, "yes");
    GOES_AND_COMES(VALUE_BOOL, bool, "no");
    CHECK(value_from_text(&row, "true", &data) == OK && data.boolean);
    CHECK(value_from_text(&row, "false", &data) == OK && !data.boolean);
    CHECK(refused(VALUE_BOOL, "") && refused(VALUE_BOOL, "1") && refused(VALUE_BOOL, "yes "));

    GOES_AND_COMES(VALUE_NAMED, int, "red");
    GOES_AND_COMES(VALUE_NAMED, int, "blue");
    CHECK(refused(VALUE_NAMED, "") && refused(VALUE_NAMED, "gree") && refused(VALUE_NAMED, "1"));
    CHECK(reads_as(VALUE_NAMED, &outside, "unknown (3)"));

    GOES_AND_COMES(VALUE_ERROR, Error, "ok");
    GOES_AND_COMES(VALUE_ERROR, Error, "not answering");
    GOES_AND_COMES(VALUE_ERROR, Error, "no chip at this address");
    CHECK(refused(VALUE_ERROR, "") && refused(VALUE_ERROR, "unknown error"));
}

static void test_text(void)
{
    char small[4] = "abc", longest[VALUE_TEXT_SIZE], too_long[VALUE_TEXT_SIZE + 1],
         cut[VALUE_TEXT_SIZE];
    const char *pointer = small, *none = NULL;
    Value row = row_of(VALUE_TEXT);
    ValueData data;

    CHECK(reads_as(VALUE_TEXT, small, "abc") && reads_as(VALUE_TEXT, "", ""));
    CHECK(reads_as(VALUE_TEXT_POINTER, &pointer, "abc"));
    CHECK(reads_as(VALUE_TEXT_POINTER, &none, ""));

    memset(longest, 'x', sizeof longest);
    longest[VALUE_TEXT_SIZE - 1] = '\0';
    memset(too_long, 'x', sizeof too_long);
    too_long[VALUE_TEXT_SIZE] = '\0';
    memcpy(cut, longest, sizeof cut);
    memcpy(cut + VALUE_TEXT_SIZE - 4, "...", 4);
    pointer = too_long;
    CHECK(reads_as(VALUE_TEXT, longest, longest));
    CHECK(reads_as(VALUE_TEXT, too_long, cut) && reads_as(VALUE_TEXT_POINTER, &pointer, cut));

    CHECK(value_from_text(&row, longest, &data) == OK && strcmp(data.text, longest) == 0);
    CHECK(refused(VALUE_TEXT, too_long));
}

/* The clock starts near 0, so these moments are before its start; only the difference counts. */
static bool age_reads_as(uint64_t age_us, const char *expected)
{
    uint64_t when = time_now_us() - age_us;

    return reads_as(VALUE_TIME, &when, expected);
}

static void test_time(void)
{
    uint64_t never = 0, later = time_now_us() + 100 * SECOND;
    Value row = row_of(VALUE_TIME);
    ValueData data;

    CHECK(reads_as(VALUE_TIME, &never, "never"));
    CHECK(reads_as(VALUE_TIME, &later, "0 s ago"));
    CHECK(age_reads_as(SECOND / 100, "0 s ago"));
    CHECK(age_reads_as(5 * SECOND, "5 s ago"));
    CHECK(age_reads_as(60 * SECOND, "1 min ago"));
    CHECK(age_reads_as(59 * 60 * SECOND, "59 min ago"));
    CHECK(age_reads_as(3 * 3600 * SECOND, "3 h ago"));
    CHECK(age_reads_as(49 * 3600 * SECOND, "2 d ago"));
    CHECK(value_from_text(&row, "never", &data) == ERROR_NOT_SUPPORTED);
}

static bool allows(const Value *row, const char *text)
{
    ValueData data;

    return value_from_text(row, text, &data) == OK && value_allowed(row, &data);
}

static bool is_normal(const Value *row, const char *text)
{
    ValueData data;

    return value_from_text(row, text, &data) == OK && value_normal(row, &data);
}

static void test_limits(void)
{
    Value volume = { "volume", VALUE_UNSIGNED, .max = 100 };
    Value level = { "level", VALUE_INT, .min = -10, .max = -5 };
    Value big = { "big", VALUE_UNSIGNED64, .min = 1, .max = INT64_MAX };
    Value any = { "any", VALUE_INT, .normal_min = -3 };
    Value heat = { "heat", VALUE_UNSIGNED64, .normal_min = 10, .normal_max = 20 };
    Value cold = { "cold", VALUE_INT64, .normal_max = -1 };
    ValueData data;

    CHECK(allows(&volume, "0") && allows(&volume, "100") && !allows(&volume, "101"));
    CHECK(!allows(&level, "-11") && allows(&level, "-10") && allows(&level, "-5"));
    CHECK(!allows(&level, "-4") && !allows(&level, "0"));
    CHECK(!allows(&big, "0") && allows(&big, "9223372036854775807"));
    CHECK(!allows(&big, "9223372036854775808"));
    CHECK(allows(&any, "-2147483648") && allows(&any, "2147483647"));

    CHECK(is_normal(&any, "-3") && !is_normal(&any, "-4") && is_normal(&any, "2147483647"));
    CHECK(!is_normal(&heat, "9") && is_normal(&heat, "10") && is_normal(&heat, "20"));
    CHECK(!is_normal(&heat, "21") && !is_normal(&heat, "18446744073709551615"));
    CHECK(is_normal(&cold, "-1") && !is_normal(&cold, "0"));

    /* What didn't come from text. */
    data = (ValueData){ .type = VALUE_INT, .number = 50 };
    CHECK(!value_allowed(&volume, &data));
    data = (ValueData){ .type = VALUE_INT, .number = 2147483648 };
    CHECK(!value_allowed(&any, &data));
    data = (ValueData){ .type = VALUE_NAMED, .number = 3 };
    CHECK(!value_allowed(&(Value){ "color", VALUE_NAMED, .names = colors }, &data));
}

void kernel_main(void)
{
    test_numbers();
    test_names();
    test_text();
    test_time();
    test_limits();
    test_end();
}

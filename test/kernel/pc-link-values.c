/* The arguments and results of the PC's calls, as they are written on the PC link. */
#include "pc-link/values.h"

#include <math.h>

#include "pc-link/packet.h"
#include "pc-link/resource-calls.h"
#include "pc-link/signatures.h"
#include "calls.h"
#include "test.h"

#define LETTERS "ndtbNT"
#define LAST_CALL 200 /* more than there are */

static uint8_t bytes[PACKET_DATA_MAX];
static size_t bytes_size;
static LinkValue values[SIGNATURE_MAX];
static _Alignas(8) char memory[4 * PACKET_DATA_MAX];

/* Reads what is in bytes. */
static bool read_all(const char *letters, size_t size)
{
    size_t needed;

    if (!values_check(letters, bytes, size, &needed))
        return false;
    CHECK(needed <= sizeof memory - 1);
    memset(memory, 0x55, sizeof memory);
    values_read(letters, bytes, size, memory, values);
    CHECK(memory[needed] == 0x55);
    return true;
}

static void write_all(const char *letters, const LinkValue *from)
{
    bytes_size = values_write(letters, from, bytes, sizeof bytes);
}

/* As doc/internals/pc-link.md has them. */
static void test_known(void)
{
    static const int64_t numbers[] = { 1, -1 };
    static const char *const texts[] = { "a", "" };
    static const LinkValue all[] = {
        { .number = -2 }, { .decimal = 1.5 }, { .text = "\xc3\xa9" }, { .data = { "\0\1\2", 3 } },
        { .numbers = { numbers, 2 } }, { .texts = { texts, 2 } },
    };
    static const uint8_t known[] = {
        0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,             /* n */
        0, 0, 0, 0, 0, 0, 0xf8, 0x3f,                               /* d */
        2, 0, 0, 0, 0xc3, 0xa9,                                     /* t */
        3, 0, 0, 0, 0, 1, 2,                                        /* b */
        2, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,                         /* N */
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        2, 0, 0, 0, 1, 0, 0, 0, 'a', 0, 0, 0, 0,                    /* T */
    };

    write_all(LETTERS, all);
    CHECK(bytes_size == sizeof known && memcmp(bytes, known, sizeof known) == 0);
    CHECK(read_all(LETTERS, bytes_size));
    CHECK(values[0].number == -2 && values[1].decimal == 1.5 && strcmp(values[2].text, "\xc3\xa9") == 0);
    CHECK(values[3].data.size == 3 && memcmp(values[3].data.at, "\0\1\2", 3) == 0);
    CHECK(values[4].numbers.count == 2 && values[4].numbers.at[0] == 1 && values[4].numbers.at[1] == -1);
    CHECK(values[5].texts.count == 2 && strcmp(values[5].texts.at[0], "a") == 0 &&
          strcmp(values[5].texts.at[1], "") == 0);

    /* Cut at every byte, and one too many. */
    for (size_t size = 0; size < bytes_size; size++)
        CHECK(!read_all(LETTERS, size));
    CHECK(!read_all(LETTERS, bytes_size + 1));
    for (size_t room = 0; room < bytes_size; room++)
        CHECK(values_write(LETTERS, all, memory, room) == 0);
}

static void test_extremes(void)
{
    static const int64_t numbers[] = { INT64_MIN, INT64_MAX, 0, 1, -1 };
    static const double decimals[] = { INFINITY, -INFINITY, -0.0, 1e308, 5e-324 };
    static char text[PACKET_DATA_MAX - 4 + 1];

    for (int i = 0; i < 5; i++) {
        write_all("nd", (LinkValue[]){ { .number = numbers[i] }, { .decimal = decimals[i] } });
        CHECK(read_all("nd", bytes_size) && values[0].number == numbers[i]);
        CHECK(memcmp(&values[1].decimal, &decimals[i], 8) == 0);
    }
    write_all("d", &(LinkValue){ .decimal = NAN });
    CHECK(read_all("d", bytes_size) && isnan(values[0].decimal));

    /* The largest text. */
    memset(text, 'x', sizeof text - 1);
    write_all("t", &(LinkValue){ .text = text });
    CHECK(bytes_size == PACKET_DATA_MAX && read_all("t", bytes_size) && strcmp(values[0].text, text) == 0);

    /* Zeros are empty, and need no memory but for the end of a text. */
    write_all(LETTERS, (LinkValue[6]){ 0 });
    CHECK(bytes_size == 8 + 8 + 4 + 4 + 4 + 4 && read_all(LETTERS, bytes_size));
    CHECK(values[2].text[0] == '\0' && !values[3].data.size && !values[4].numbers.count &&
          !values[5].texts.count);
    CHECK(read_all("", 0) && !read_all("", 1));
    CHECK(values_write("", NULL, bytes, sizeof bytes) == 0);
}

static void test_wrong(void)
{
    static const uint32_t sizes[] = { UINT32_MAX, UINT32_MAX - 3, 0x80000000, 0x20000001, 0x40000001 };

    /* A size of 4 GB, in each that has one. */
    for (int i = 0; i < 5; i++) {
        memset(bytes, 'x', sizeof bytes);
        memcpy(bytes, &sizes[i], 4);
        CHECK(!read_all("t", sizeof bytes) && !read_all("b", sizeof bytes));
        CHECK(!read_all("N", sizeof bytes) && !read_all("T", sizeof bytes));
    }
    write_all("b", &(LinkValue){ .data = { "a\0b", 3 } }); /* written alike */
    CHECK(read_all("b", bytes_size) && !read_all("t", bytes_size));
    write_all("b", &(LinkValue){ .data = { "ab\0", 3 } });
    CHECK(!read_all("t", bytes_size));
}

/* The first data is where its place is, as in resource-calls.c. */
static void test_in_place(void)
{
    memcpy(bytes + 4, "hello", 5);
    write_all("bn", (LinkValue[]){ { .data = { bytes + 4, 5 } }, { .number = 7 } });
    CHECK(bytes_size == 17 && read_all("bn", bytes_size) && memcmp(values[0].data.at, "hello", 5) == 0 &&
          values[1].number == 7);
}

/* Each signature has a function, with the same letters, and each function a signature. */
static void test_tables(void)
{
    for (uint32_t call = 0; call < LAST_CALL; call++) {
        int count = 0;

        for (const Signature *s = signatures; s->call; s++)
            if (s->call == call) {
                count++;
                CHECK(strspn(s->arguments, LETTERS) == strlen(s->arguments));
                CHECK(strspn(s->results, LETTERS) == strlen(s->results));
            }
        CHECK(call == 0 || count == (resource_call_exists(call) ? 1 : 0));
    }
    CHECK(!resource_call_exists(CALL_INTROSPECT) && !resource_call_exists(CALL_BLOCK_MAP));
}

#ifndef ESP_PLATFORM
/* Whatever comes, nothing is read or written outside. What is accepted is the same once written again. */
static void test_random(void)
{
    static uint8_t again[PACKET_DATA_MAX];
    uint32_t state = 1;
    int good = 0;

#define RANDOM() (state = state * 1664525u + 1013904223u, state >> 16)
    for (int round = 0; round < 100000; round++) {
        char letters[4] = "";
        size_t size = RANDOM() % 25;

        for (uint32_t i = 0, count = 1 + RANDOM() % 3; i < count; i++)
            letters[i] = LETTERS[RANDOM() % 6];
        for (size_t i = 0; i < size; i++) /* mostly small, or no size would fit */
            bytes[i] = RANDOM() % 4 ? 0 : RANDOM() % 8 ? RANDOM() % 5 : RANDOM();
        if (!read_all(letters, size))
            continue;
        good++;
        CHECK(values_write(letters, values, again, sizeof again) == size && memcmp(again, bytes, size) == 0);
    }
    CHECK(good > 1000);
}
#endif

void kernel_main(void)
{
    test_known();
    test_extremes();
    test_wrong();
    test_in_place();
    test_tables();
#ifndef ESP_PLATFORM
    test_random();
#endif
    test_end();
}

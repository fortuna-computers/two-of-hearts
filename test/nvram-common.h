/* What the tests of both NVRAMs, test/pc/nvram.c and test/nano/nvram.c, have in common. Include
 * pc.h or nano.h first, for nvram_driver. All names begin with "test-", since the board's NVRAM is
 * the real one. A restart of the driver stands for turning the computer off and on. */
#ifndef TEST_NVRAM_COMMON_H
#define TEST_NVRAM_COMMON_H

#include "devices/nvram.h"
#include "test.h"

static Device *current;

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
}

static NvramEvents events = { .common = { DEVICE_NVRAM, added_event, removed_event } };

static bool off_and_on(void)
{
    return driver_restart(&nvram_driver.common) == OK && current;
}

static Error set(const char *name, const char *text)
{
    return nvram_set(current, name, text, strlen(text));
}

static bool has(const char *name, const void *data, size_t size)
{
    static char found[NVRAM_VALUE_MAX];
    size_t got = 0;

    return nvram_get(current, name, found, sizeof found, &got) == OK && got == size &&
           memcmp(found, data, size) == 0;
}

static bool has_text(const char *name, const char *text)
{
    return has(name, text, strlen(text));
}

static bool has_none(const char *name)
{
    char found[8];
    size_t got;

    return nvram_get(current, name, found, sizeof found, &got) == ERROR_NVRAM_NO_VALUE;
}

static void test_values(void)
{
    CHECK(has_none("test-a") && nvram_remove(current, "test-a") == ERROR_NVRAM_NO_VALUE);
    CHECK(set("test-a", "a long value") == OK && has_text("test-a", "a long value"));
    CHECK(set("test-a", "short") == OK && has_text("test-a", "short"));
    CHECK(off_and_on() && has_text("test-a", "short"));
    CHECK(nvram_remove(current, "test-a") == OK && has_none("test-a"));
    CHECK(nvram_remove(current, "test-a") == ERROR_NVRAM_NO_VALUE);
    CHECK(off_and_on() && has_none("test-a"));
}

static void test_sizes(void)
{
    static const char longest[] = "test-6789012345", too_long[] = "test-67890123456";
    static char large[NVRAM_VALUE_MAX + 1];
    size_t got;

    for (size_t i = 0; i < sizeof large; i++)
        large[i] = (char)(i * 7);
    CHECK(nvram_set(current, "test-a", large, 1) == OK && has("test-a", large, 1));
    CHECK(nvram_set(current, "test-a", large, NVRAM_VALUE_MAX) == OK);
    CHECK(has("test-a", large, NVRAM_VALUE_MAX));
    CHECK(nvram_set(current, "test-a", large, 0) == ERROR_BAD_REQUEST);
    CHECK(nvram_set(current, "test-a", large, NVRAM_VALUE_MAX + 1) == ERROR_BAD_REQUEST);
    CHECK(has("test-a", large, NVRAM_VALUE_MAX));

    CHECK(set(longest, "15") == OK && has_text(longest, "15"));
    CHECK(set("", "0") == ERROR_BAD_REQUEST);
    CHECK(set(too_long, "16") == ERROR_BAD_REQUEST);
    CHECK(nvram_get(current, "", large, 1, &got) == ERROR_BAD_REQUEST);
    CHECK(nvram_get(current, too_long, large, 1, &got) == ERROR_BAD_REQUEST);
    CHECK(nvram_remove(current, "") == ERROR_BAD_REQUEST);
    CHECK(nvram_remove(current, too_long) == ERROR_BAD_REQUEST);
    CHECK(nvram_remove(current, longest) == OK && nvram_remove(current, "test-a") == OK);
}

static void test_small_buffer(void)
{
    char buffer[4] = "xyz";
    size_t got = 0;

    CHECK(set("test-a", "12345") == OK);
    CHECK(nvram_get(current, "test-a", buffer, sizeof buffer, &got) == ERROR_BAD_REQUEST);
    CHECK(got == 5 && memcmp(buffer, "xyz", 4) == 0);
    CHECK(nvram_get(current, "test-a", NULL, 0, &got) == ERROR_BAD_REQUEST && got == 5);
    CHECK(nvram_remove(current, "test-a") == OK);
}

/* Each name is the value too, so two that became one would show. */
static void test_names(const char *const names[], int count)
{
    for (int i = 0; i < count; i++)
        CHECK(set(names[i], names[i]) == OK);
    CHECK(off_and_on());
    for (int i = 0; i < count; i++)
        CHECK(has_text(names[i], names[i]));
    for (int i = 0; i < count; i++)
        CHECK(nvram_remove(current, names[i]) == OK);
}

#endif

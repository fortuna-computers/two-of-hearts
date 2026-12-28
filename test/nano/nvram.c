/* The Nano's NVRAM, through nvram.h. It is the board's real one: only names that begin with
 * "test-" are used, and they are removed. The argument says which part of the test: "set" leaves a
 * value, and "kept" finds it after a reset. */
#include "nano.h"

#include "build/tests.h"
#include "log.h"
#include "nvram-common.h"

#define VALUE_SIZE 1000
/* How many of that size must fit at least, and can at most, in 64 KB. */
#define FULL_MIN 40
#define FULL_MAX 64
#define CHANGES 200

static const char *const odd_names[] = {
    "test-a/b", "test-..", "test-%2F", "test-\xc3\xa9", "test-A", "test-a", "test- ", "test-\n",
};
#define ODD_NAMES ((int)(sizeof odd_names / sizeof odd_names[0]))

static char data[VALUE_SIZE];

static const char *full_name(int i)
{
    static char name[NVRAM_NAME_MAX + 1];

    snprintf(name, sizeof name, "test-full%d", i);
    return name;
}

/* What a test that was cut off may have left. */
static void remove_all(void)
{
    nvram_remove(current, "test-6789012345");
    nvram_remove(current, "test-kept");
    for (int i = 0; i < ODD_NAMES; i++) /* test-a too */
        nvram_remove(current, odd_names[i]);
    for (int i = 0; i <= FULL_MAX; i++)
        nvram_remove(current, full_name(i));
}

/* Each value has its own bytes. */
static const char *full_data(int i)
{
    memset(data, i + 1, sizeof data);
    return data;
}

static void test_full(void)
{
    int count = 0;
    Error e = OK;

    while (count <= FULL_MAX &&
           (e = nvram_set(current, full_name(count), full_data(count), VALUE_SIZE)) == OK)
        count++;
    log_info("test", "%d values of %d bytes fit", count, VALUE_SIZE);
    CHECK(e == ERROR_NVRAM_FULL && count >= FULL_MIN && count <= FULL_MAX);
    CHECK(has_none(full_name(count)));
    CHECK(off_and_on());
    for (int i = 0; i < count; i++)
        CHECK(has(full_name(i), full_data(i), VALUE_SIZE));

    CHECK(nvram_remove(current, full_name(0)) == OK);
    CHECK(nvram_set(current, full_name(count), full_data(count), VALUE_SIZE) == OK);
    for (int i = 1; i <= count; i++) {
        CHECK(has(full_name(i), full_data(i), VALUE_SIZE));
        CHECK(nvram_remove(current, full_name(i)) == OK);
    }
}

/* More than the partition holds, so NVS must free its pages. */
static void test_changes(void)
{
    uint64_t slowest = 0;
    int wrong = 0;

    for (int i = 0; i < CHANGES; i++) {
        full_data(i);
        uint64_t start = time_now_us();
        wrong += nvram_set(current, "test-a", data, VALUE_SIZE) != OK;
        uint64_t took = time_now_us() - start;
        if (took > slowest)
            slowest = took;
        wrong += !has("test-a", data, VALUE_SIZE);
    }
    CHECK(wrong == 0);
    log_info("test", "the slowest of %d changes took %u us", CHANGES, (unsigned)slowest);
    CHECK(nvram_remove(current, "test-a") == OK);
}

/* Not all the drivers: with the variables of all the tests, the internal RAM is too little for c6. */
static Driver *const only_this[] = { &nvram_driver.common, NULL };

void kernel_main(void)
{
    events_register(&events.common);
    drivers_start(only_this);
    CHECK(current != NULL);
    if (!current)
        test_end();
    if (strcmp(test_argument, "set") == 0) {
        CHECK(set("test-kept", "still here") == OK);
    } else if (strcmp(test_argument, "kept") == 0) {
        CHECK(has_text("test-kept", "still here"));
        CHECK(nvram_remove(current, "test-kept") == OK);
    } else {
        CHECK(strcmp(current->name, "flash NVRAM") == 0);
        remove_all();
        test_values();
        test_sizes();
        test_small_buffer();
        test_names(odd_names, ODD_NAMES);
        test_full();
        test_changes();
        remove_all();
    }
    drivers_stop();
    CHECK(!current);
    test_end();
}

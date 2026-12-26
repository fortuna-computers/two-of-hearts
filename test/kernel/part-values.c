/* The values of a module and of three drivers, all fake: reading, changing, lists, and what looks
 * wrong. */
#include "part.h"

#include "driver.h"
#include "test.h"

/* ---- The module ---- */

typedef struct Item Item;
struct Item {
    unsigned first, second; /* always equal, for who holds the lock */
    Item *next;
};

static Lock module_lock;
static unsigned volume = 40, level = 5, count = 7, gaps;
static Item *items;

static Error change_volume(const ValueData *data)
{
    if (data->unsigned_number == 13)
        return ERROR_NO_ANSWER;
    lock(&module_lock);
    volume = (unsigned)data->unsigned_number;
    unlock(&module_lock);
    return OK;
}

static const Value item_values[] = {
    { "first", VALUE_UNSIGNED, .offset = offsetof(Item, first) },
    { "second", VALUE_UNSIGNED, .offset = offsetof(Item, second) },
    { 0 },
};

static const Value module_values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100, .change = change_volume },
    { "level", VALUE_UNSIGNED, &level, .min = 2, .max = 9, .writable = true, .normal_min = 3,
      .normal_max = 8 },
    { "count", VALUE_UNSIGNED, &count, .normal_min = 1 },
    { "gaps", VALUE_UNSIGNED, &gaps, .normal_max = 100 },
    { "items", VALUE_LIST, &items, .next = offsetof(Item, next), .item = item_values },
    { 0 },
};

static Part module = { .name = "module", .lock = &module_lock, .values = module_values };
static Part bare = { .name = "bare" };

/* ---- The drivers ---- */

static unsigned speed = 1, power = 1;

static Error start(void);

static Error fail(void)
{
    return ERROR_NO_ANSWER;
}

static void stop(void)
{
}

static Error change_power(const ValueData *data)
{
    power = (unsigned)data->unsigned_number;
    return OK;
}

static const Value driver_values[] = {
    { "speed", VALUE_UNSIGNED, &speed, .writable = true },
    { "power", VALUE_UNSIGNED, &power, .change = change_power },
    { 0 },
};

static Driver good = {
    .part = { .name = "good", .values = driver_values }, .start = start, .stop = stop
};
static Driver bad = { .part = { .name = "bad" }, .start = fail, .stop = stop };
static Driver above = { .part = { .name = "above" }, .uses = &bad, .start = fail, .stop = stop };
static Driver *const list[] = { &good, &bad, &above, NULL };

static Error start(void)
{
    CHECK(device_add(&good, "one", NULL) && device_add(&good, "two", NULL));
    return OK;
}

/* ---- Help ---- */

static PartValue find(Part *part, const char *name)
{
    PartValue value = { 0 };

    CHECK(part_value_find(part, name, &value));
    return value;
}

static bool reads_as(Part *part, const char *name, const char *expected)
{
    PartValue value = find(part, name);
    ValueData data;
    char text[VALUE_TEXT_SIZE];

    if (part_value_read(&value, &data) != OK)
        return false;
    value_to_text(value.row, &data, text, sizeof text);
    return strcmp(text, expected) == 0;
}

static Error change(Part *part, const char *name, const char *text)
{
    PartValue value = find(part, name);
    ValueData data;
    Error e = value_from_text(value.row, text, &data);

    return e == OK ? part_value_change(&value, &data) : e;
}

static bool has_problems(Part *part, const char *expected)
{
    char text[512];

    if (part_problems(part, text, sizeof text) == strlen(expected) && strcmp(text, expected) == 0)
        return true;
    test_print("found: ");
    test_print(text);
    return false;
}

/* ---- The tests ---- */

static void check_names(Part *part, const char *const expected[])
{
    PartValue value;
    unsigned i = 0;

    for (; expected[i]; i++) {
        CHECK(part_value_at(part, i, &value));
        CHECK(value.part == part && strcmp(value.row->name, expected[i]) == 0);
    }
    CHECK(!part_value_at(part, i, &value));
}

static void test_finding(void)
{
#define COMMON "state", "error", "errors", "restarts", "last_error", "last_error_time"
    PartValue value;

    check_names(&module, (const char *const[]){ "volume", "level", "count", "gaps", "items", COMMON,
                                                NULL });
    check_names(&bare, (const char *const[]){ COMMON, NULL });
    check_names(&good.part, (const char *const[]){ "speed", "power", COMMON, "devices", NULL });
    CHECK(find(&module, "count").where == &count && find(&module, "count").lock == &module_lock);
    CHECK(find(&good.part, "speed").lock == NULL);
    CHECK(!part_value_find(&module, "coun", &value) && !part_value_find(&module, "", &value));
    CHECK(!part_value_find(&module, "devices", &value));
}

static void test_common_rows(void)
{
    CHECK(reads_as(&module, "state", "working") && reads_as(&module, "error", "ok"));
    CHECK(reads_as(&module, "errors", "0") && reads_as(&module, "restarts", "0"));
    CHECK(reads_as(&module, "last_error", "ok"));
    CHECK(reads_as(&module, "last_error_time", "never"));
    CHECK(reads_as(&bad.part, "state", "failed") && reads_as(&bad.part, "errors", "1"));
    CHECK(reads_as(&bad.part, "error", "not answering"));
    CHECK(reads_as(&bad.part, "last_error", "not answering"));
    CHECK(reads_as(&bad.part, "last_error_time", "0 s ago"));
    CHECK(change(&module, "errors", "0") == ERROR_NOT_SUPPORTED);
    CHECK(change(&good.part, "state", "failed") == ERROR_NOT_SUPPORTED);
}

static void test_changes(void)
{
    PartValue value = find(&module, "level");

    CHECK(change(&module, "count", "8") == ERROR_NOT_SUPPORTED && count == 7);

    CHECK(change(&module, "level", "2") == OK && level == 2);
    CHECK(change(&module, "level", "9") == OK && level == 9);
    CHECK(change(&module, "level", "1") == ERROR_BAD_REQUEST);
    CHECK(change(&module, "level", "10") == ERROR_BAD_REQUEST);
    CHECK(part_value_change(&value, &(ValueData){ .type = VALUE_BOOL }) == ERROR_BAD_REQUEST);
    CHECK(level == 9 && change(&module, "level", "5") == OK);

    CHECK(change(&module, "volume", "100") == OK && reads_as(&module, "volume", "100"));
    CHECK(change(&module, "volume", "101") == ERROR_BAD_REQUEST);
    CHECK(change(&module, "volume", "13") == ERROR_NO_ANSWER && volume == 100);

    CHECK(change(&good.part, "speed", "4294967295") == OK && speed == 4294967295);
    CHECK(change(&good.part, "power", "3") == OK && power == 3);
}

static bool item_is(unsigned number, unsigned expected)
{
    PartValue value = find(&module, "items");
    ValueData data[2];

    return part_value_item(&value, number, data, 2) == ITEM_OK &&
           data[0].unsigned_number == expected && data[1].unsigned_number == expected;
}

static ItemStatus item_status(unsigned number)
{
    PartValue value = find(&module, "items");
    ValueData data[2];

    return part_value_item(&value, number, data, 2);
}

static void test_lists(void)
{
    PartValue value = find(&module, "items");
    ValueData data[2] = { 0 };
    Item *many = mem_alloc((PART_LIST_MAX + 1) * sizeof *many);

    CHECK(part_value_read(&value, data) == ERROR_BAD_REQUEST);
    CHECK(item_status(0) == ITEM_NONE && item_status(5000) == ITEM_NONE);
    CHECK(many != NULL);
    if (!many)
        return;
    for (unsigned i = 0; i <= PART_LIST_MAX; i++)
        many[i] = (Item){ i, i, i < PART_LIST_MAX ? &many[i + 1] : NULL };

    items = &many[PART_LIST_MAX]; /* one */
    CHECK(item_is(0, PART_LIST_MAX) && item_status(1) == ITEM_NONE);
    items = &many[1]; /* as many as are read */
    CHECK(item_is(PART_LIST_MAX - 1, PART_LIST_MAX) && item_status(PART_LIST_MAX) == ITEM_NONE);
    items = &many[0]; /* one more */
    CHECK(item_is(PART_LIST_MAX - 1, PART_LIST_MAX - 1));
    CHECK(item_status(PART_LIST_MAX) == ITEM_TOO_MANY && item_status(5000) == ITEM_TOO_MANY);

    /* Only as many values as there is room for, or as there are. */
    data[1].unsigned_number = 77;
    CHECK(part_value_item(&value, 3, data, 1) == ITEM_OK && data[0].unsigned_number == 3);
    CHECK(data[1].unsigned_number == 77);

    /* Number 1 goes away between two reads. */
    CHECK(item_is(0, 0));
    many[0].next = &many[2];
    CHECK(item_is(1, 2));

    many[0].next = &many[0];
    CHECK(item_is(999, 0) && item_status(1000) == ITEM_TOO_MANY);
    items = NULL;
    mem_free(many);
}

static void test_devices(void)
{
    PartValue value = find(&good.part, "devices");
    ValueData name;

    CHECK(part_value_item(&value, 0, &name, 1) == ITEM_OK && strcmp(name.text, "two") == 0);
    CHECK(part_value_item(&value, 1, &name, 1) == ITEM_OK && strcmp(name.text, "one") == 0);
    CHECK(part_value_item(&value, 2, &name, 1) == ITEM_NONE);
    value = find(&bad.part, "devices");
    CHECK(part_value_item(&value, 0, &name, 1) == ITEM_NONE);
}

static atomic_bool writer_goes_on, writer_ended;

/* The first sleep lets a reader that takes no lock see only half. The second gives the lock away:
 * on one core, the reader might otherwise never get it. */
static void write_pairs(void *arg)
{
    Item *item = arg;

    while (atomic_load(&writer_goes_on)) {
        lock(&module_lock);
        item->first++;
        thread_sleep(1);
        item->second++;
        unlock(&module_lock);
        thread_sleep(1);
    }
    atomic_store(&writer_ended, true);
}

static void test_two_threads(void)
{
    static Item item;
    PartValue value = find(&module, "items");
    ValueData data[2];
    int halves = 0;

    items = &item;
    atomic_store(&writer_goes_on, true);
    CHECK(thread_create("writer", write_pairs, &item, 4096, PRIORITY_NORMAL) != NULL);
    uint64_t start_us = time_now_us();
    while (time_now_us() - start_us < 200000) {
        CHECK(part_value_item(&value, 0, data, 2) == ITEM_OK);
        halves += data[0].unsigned_number != data[1].unsigned_number;
    }
    atomic_store(&writer_goes_on, false);
    while (!atomic_load(&writer_ended))
        thread_sleep(1);
    CHECK(halves == 0 && item.first > 0);
    items = NULL;
}

static void test_problems(void)
{
    char text[20];
    size_t length;

    CHECK(has_problems(&module, "") && has_problems(&bare, "") && has_problems(&good.part, ""));
    CHECK(has_problems(&bad.part, "bad: failed: not answering\n"
                                  "bad: error 0 s ago: not answering "
                                  "(1 since the computer started)\n"));
    CHECK(has_problems(&above.part, "above: failed: bad failed\n"));

    count = 0;
    gaps = 101;
    level = 2;
    CHECK(has_problems(&module, "module: level is 2, normally from 3 to 8\n"
                                "module: count is 0, normally at least 1\n"
                                "module: gaps is 101, normally at most 100\n"));
    length = part_problems(&module, text, sizeof text);
    CHECK(length > sizeof text && strcmp(text, "module: level is 2,") == 0);
    CHECK(part_problems(&module, NULL, 0) == length);
    count = 1;
    gaps = 100;
    level = 3;
    CHECK(has_problems(&module, ""));

    part_count_error(&module, ERROR_NO_MEMORY);
    module.counts.last_error_us = time_now_us() - 599 * 1000000ull;
    CHECK(has_problems(&module, "module: error 9 min ago: not enough memory "
                                "(1 since the computer started)\n"));
    module.counts.last_error_us = time_now_us() - 600 * 1000000ull;
    CHECK(has_problems(&module, ""));
}

static void test_stopped(void)
{
    drivers_stop();
    CHECK(change(&good.part, "speed", "5") == ERROR_GONE && speed != 5);
    CHECK(change(&good.part, "power", "5") == ERROR_GONE && power != 5);
    CHECK(reads_as(&good.part, "power", "3") && reads_as(&good.part, "state", "stopped"));
    CHECK(change(&module, "level", "5") == OK && level == 5);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    part_register(&module);
    part_register(&bare);
    drivers_start(list);

    test_finding();
    test_common_rows();
    test_changes();
    test_lists();
    test_devices();
    test_two_threads();
    test_problems();
    test_stopped();
    test_end();
}

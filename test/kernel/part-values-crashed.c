/* The values and actions after a kernel crash: no locks, only plain writes, and only the actions
 * that say so. There is no way back, so it is
 * a test of its own. */
#include "part.h"

#include "driver.h"
#include "log.h"
#include "test.h"

typedef struct Item Item;
struct Item {
    unsigned number;
    Item *next;
};

static Lock module_lock;
static unsigned volume = 40, level = 5;
static Item item = { .number = 3 }, *items = &item;

static Error change_volume(const ValueData *data)
{
    volume = (unsigned)data->unsigned_number;
    return OK;
}

static const Value item_values[] = {
    { "number", VALUE_UNSIGNED, .offset = offsetof(Item, number) },
    { 0 },
};

static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .change = change_volume },
    { "level", VALUE_UNSIGNED, &level, .max = 9, .writable = true },
    { "items", VALUE_LIST, &items, .next = offsetof(Item, next), .item = item_values },
    { 0 },
};

static int runs;

static Error run(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    runs++;
    snprintf(answer, size, "%llu", (unsigned long long)arguments[0].unsigned_number);
    return OK;
}

static const Value arguments[] = { { "number", VALUE_UNSIGNED, .max = 9 }, { 0 } };

static const Action actions[] = {
    { "normal", arguments, .run = run },
    { "safe", arguments, .run = run, .after_crash = true },
    { 0 },
};

static Part module = {
    .name = "module", .lock = &module_lock, .values = values, .actions = actions
};

static Error start(void)
{
    return OK;
}

static void stop(void)
{
}

static Driver driver = {
    .part = { .name = "driver", .lock = &module_lock, .values = values, .actions = actions },
    .start = start, .stop = stop
};
static Driver *const list[] = { &driver, NULL };

static atomic_bool held;

static void hold_lock(void *arg)
{
    (void)arg;
    lock(&module_lock);
    atomic_store(&held, true);
    for (;;)
        thread_sleep(FOREVER);
}

static Error act(Part *part, const char *name, const char *number, char *answer, size_t size)
{
    return part_action_run(part, part_action_find(part, name), &number, 1, answer, size);
}

static void test_actions(Part *part)
{
    char answer[40];

    runs = 0;
    CHECK(act(part, "normal", "4", answer, sizeof answer) == ERROR_NOT_SUPPORTED);
    CHECK(runs == 0 && answer[0] == '\0');
    CHECK(act(part, "safe", "4", answer, sizeof answer) == OK);
    CHECK(runs == 1 && strcmp(answer, "4") == 0);
    CHECK(act(part, "safe", "10", answer, sizeof answer) == ERROR_BAD_REQUEST && runs == 1);
}

static void test_part(Part *part)
{
    PartValue value;
    PartStatus status;
    PartCounts counts;
    ValueData data;
    char text[64];

    CHECK(part_value_find(part, "volume", &value));
    CHECK(part_value_read(&value, &data) == OK && data.unsigned_number == 40);
    CHECK(part_value_change(&value, &data) == ERROR_NOT_SUPPORTED);

    CHECK(part_value_find(part, "items", &value));
    CHECK(part_value_item(&value, 0, &data, 1) == ITEM_OK && data.unsigned_number == 3);

    CHECK(part_value_find(part, "level", &value));
    data.unsigned_number = 7;
    level = 5;
    CHECK(part_value_change(&value, &data) == OK && level == 7);
    data.unsigned_number = 10;
    CHECK(part_value_change(&value, &data) == ERROR_BAD_REQUEST && level == 7);

    part_status(part, &status);
    part_counts(part, &counts);
    CHECK(status.phase == PART_WORKING && counts.errors == 0);
    CHECK(part_problems(part, text, sizeof text) == 0);
}

void kernel_main(void)
{
    lock_init(&module_lock);
    part_register(&module);
    drivers_start(list);
    CHECK(thread_create("holder", hold_lock, NULL, 4096, PRIORITY_NORMAL) != NULL);
    while (!atomic_load(&held))
        thread_sleep(1);

    log_drain(); /* from here on test_print doesn't wait for the lines */
    parts_crashed();
    test_part(&module);
    test_part(&driver.part);
    test_actions(&module);
    test_actions(&driver.part);
    CHECK(part_action_run(&driver.part, part_action_find(&driver.part, "restart"), NULL, 0, NULL,
                          0) == ERROR_NOT_SUPPORTED);
    test_end();
}

/* Misusing the interface must be a kernel crash on the PC: on the Nano it would hang or corrupt.
 * TEST_CASE says which misuse; test/pc/crashes.sh runs them all. */
#include <stdlib.h>

#include "driver.h"
#include "fs.h"
#include "kernel.h"
#include "resolver.h"
#include "test.h"

static Lock plain;
static IrqLock irq, other_irq;

static void unlock_plain(void *arg)
{
    (void)arg;
    unlock(&plain);
}

static void nothing(void *arg)
{
    (void)arg;
}

static void lock_twice(void)
{
    lock(&plain);
    lock(&plain);
}

static void unlock_by_another(void)
{
    lock(&plain);
    thread_create("other", unlock_plain, NULL, 4096, PRIORITY_NORMAL);
    thread_sleep(FOREVER);
}

static void irq_lock_twice(void)
{
    irq_lock(&irq);
    irq_lock(&other_irq);
}

static void lock_inside(void)
{
    irq_lock(&irq);
    lock(&plain);
}

static void sleep_inside(void)
{
    irq_lock(&irq);
    thread_sleep(0);
}

static void wake_inside(void)
{
    irq_lock(&irq);
    thread_wake(thread_self());
}

static void create_inside(void)
{
    irq_lock(&irq);
    thread_create("other", nothing, NULL, 4096, PRIORITY_NORMAL);
}

static void alloc_inside(void)
{
    irq_lock(&irq);
    mem_free(mem_alloc(1));
}

static void free_inside(void)
{
    void *p = mem_alloc(1);

    irq_lock(&irq);
    mem_free(p);
}

static Error retry_in_start(void);

static void stop_nothing(void)
{
}

static Driver driver = {
    .part = { .name = "test" }, .type = DEVICE_DISK, .start = retry_in_start, .stop = stop_nothing
};

/* start() runs in the thread "drivers". */
static Error retry_in_start(void)
{
    Recovery r = recovery_begin(&driver);

    driver_retry(&r, ERROR_NO_ANSWER);
    return OK;
}

static void retry_in_drivers(void)
{
    static Driver *const list[] = { &driver, NULL };

    drivers_start(list);
}

static void two_modules(void)
{
    static DeviceEvents one = { .type = DEVICE_DISK }, other = { .type = DEVICE_DISK };

    events_register(&one);
    events_register(&other);
}

static DeviceEvents borrower = { .type = DEVICE_DISK }, other_borrower = { .type = DEVICE_DISK };

static void borrow_twice(void)
{
    devices_borrow(&borrower);
    devices_borrow(&other_borrower);
}

static void return_of_another(void)
{
    devices_borrow(&borrower);
    devices_return(&other_borrower);
}

static void return_of_nobody(void)
{
    devices_return(&borrower);
}

static void borrow_no_type(void)
{
    static DeviceEvents none = { .type = DEVICE_NONE };

    devices_borrow(&none);
}

static void return_no_type(void)
{
    static DeviceEvents wrong = { .type = (DeviceType)99 };

    devices_return(&wrong);
}

static Error borrow_in_start(void)
{
    devices_borrow(&borrower);
    return OK;
}

static void borrow_in_drivers(void)
{
    static Driver borrowing = {
        .part = { .name = "borrowing" }, .start = borrow_in_start, .stop = stop_nothing
    };
    static Driver *const list[] = { &borrowing, NULL };

    drivers_start(list);
}

static void wrong_order(void)
{
    static Driver above = { .part = { .name = "above" }, .uses = &driver };
    static Driver *const list[] = { &above, &driver, NULL };

    drivers_start(list);
}

static Error start_nothing(void)
{
    return OK;
}

static Driver quiet = {
    .part = { .name = "quiet" }, .start = start_nothing, .stop = stop_nothing
};
static Driver *const only_quiet[] = { &quiet, NULL };

static void two_parts(void)
{
    static Part one = { .name = "same" }, other = { .name = "same" };

    part_register(&one);
    part_register(&other);
}

static void name_of_driver(void)
{
    static Part part = { .name = "quiet" };

    part_register(&part);
    drivers_start(only_quiet);
}

static void register_late(void)
{
    static Part part = { .name = "late" };

    drivers_start(only_quiet);
    part_register(&part);
}

static void no_name(void)
{
    static Part part;

    part_register(&part);
}

static void empty_name(void)
{
    static Part part = { .name = "" };

    part_register(&part);
}

static void fail_driver(void)
{
    drivers_start(only_quiet);
    part_set_failed(&quiet.part, ERROR_NO_ANSWER);
}

/* ---- Tables of values ---- */

static unsigned number;

static Error change_number(const ValueData *data)
{
    (void)data;
    return OK;
}

static void register_values(const Value *values)
{
    static Part part = { .name = "part" };

    part.values = values;
    part_register(&part);
}

static void two_values(void)
{
    static const Value values[] = {
        { "same", VALUE_UNSIGNED, .where = &number },
        { "same", VALUE_UNSIGNED, .where = &number },
        { 0 },
    };

    register_values(values);
}

static void value_no_name(void)
{
    static const Value values[] = { { .type = VALUE_UNSIGNED, .where = &number }, { 0 } };

    register_values(values);
}

static void value_of_all(void)
{
    static const Value values[] = { { "errors", VALUE_UNSIGNED, .where = &number }, { 0 } };

    register_values(values);
}

/* A module may have a value with this name, but not a driver. */
static void value_of_drivers(void)
{
    static const Value values[] = { { "devices", VALUE_UNSIGNED, .where = &number }, { 0 } };

    register_values(values);
    quiet.part.values = values;
    drivers_start(only_quiet);
}

static void two_ways_to_change(void)
{
    static const Value values[] = {
        { "both", VALUE_UNSIGNED, &number, .writable = true, .change = change_number }, { 0 }
    };

    register_values(values);
}

static void value_no_names(void)
{
    static const Value values[] = { { "color", VALUE_NAMED, .where = &number }, { 0 } };

    register_values(values);
}

static void writable_text(void)
{
    static char text[8];
    static const Value values[] = { { "text", VALUE_TEXT, text, .writable = true }, { 0 } };

    register_values(values);
}

static void limits_of_text(void)
{
    static char text[8];
    static const Value values[] = { { "text", VALUE_TEXT, text, .max = 7 }, { 0 } };

    register_values(values);
}

static void list_no_rows(void)
{
    static void *first;
    static const Value values[] = { { "list", VALUE_LIST, .where = &first }, { 0 } };

    register_values(values);
}

static void *first_item;

static void register_list(const Value *item)
{
    static Value values[2] = { { "list", VALUE_LIST, .where = &first_item } };

    values[0].item = item;
    register_values(values);
}

static void list_in_list(void)
{
    static const Value inner[] = { { "number", VALUE_UNSIGNED, .offset = 0 }, { 0 } };
    static const Value item[] = { { "inner", VALUE_LIST, .item = inner }, { 0 } };

    register_list(item);
}

static void change_in_list(void)
{
    static const Value item[] = { { "number", VALUE_UNSIGNED, .writable = true }, { 0 } };

    register_list(item);
}

static void two_in_item(void)
{
    static const Value item[] = {
        { "number", VALUE_UNSIGNED, .offset = 0 }, { "number", VALUE_UNSIGNED, .offset = 4 }, { 0 }
    };

    register_list(item);
}

/* ---- Tables of actions ---- */

static Error do_nothing(Part *part, const ValueData *arguments, char *answer, size_t size)
{
    (void)part;
    (void)arguments;
    (void)answer;
    (void)size;
    return OK;
}

static void register_actions(const Action *actions)
{
    static Part part = { .name = "part" };

    part.actions = actions;
    part_register(&part);
}

static void register_arguments(const Value *arguments)
{
    static Action actions[2] = { { "act", .run = do_nothing } };

    actions[0].arguments = arguments;
    register_actions(actions);
}

static void two_actions(void)
{
    static const Action actions[] = {
        { "same", .run = do_nothing }, { "same", .run = do_nothing }, { 0 }
    };

    register_actions(actions);
}

static void action_no_name(void)
{
    static const Action actions[] = { { "", .run = do_nothing }, { 0 } };

    register_actions(actions);
}

/* A module may have an action with this name, but not a driver. */
static void action_of_drivers(void)
{
    static const Action actions[] = { { "restart", .run = do_nothing }, { 0 } };

    register_actions(actions);
    quiet.part.actions = actions;
    drivers_start(only_quiet);
}

static void action_no_function(void)
{
    static const Action actions[] = { { "act", .help = "does nothing" }, { 0 } };

    register_actions(actions);
}

static void argument_list(void)
{
    static const Value item[] = { { "number", VALUE_UNSIGNED, .offset = 0 }, { 0 } };
    static const Value arguments[] = { { "list", VALUE_LIST, .item = item }, { 0 } };

    register_arguments(arguments);
}

static void argument_time(void)
{
    static const Value arguments[] = { { "when", .type = VALUE_TIME }, { 0 } };

    register_arguments(arguments);
}

static void argument_no_name(void)
{
    static const Value arguments[] = { { .type = VALUE_BOOL }, { 0 } };

    register_arguments(arguments);
}

static void argument_no_names(void)
{
    static const Value arguments[] = { { "color", .type = VALUE_NAMED }, { 0 } };

    register_arguments(arguments);
}

static void two_arguments(void)
{
    static const Value arguments[] = {
        { "same", .type = VALUE_BOOL }, { "same", .type = VALUE_INT }, { 0 }
    };

    register_arguments(arguments);
}

static void many_arguments(void)
{
    static const Value arguments[] = {
        { "a", .type = VALUE_INT },
        { "b", .type = VALUE_INT },
        { "c", .type = VALUE_INT },
        { "d", .type = VALUE_INT },
        { "e", .type = VALUE_INT },
        { "f", .type = VALUE_INT },
        { "g", .type = VALUE_INT },
        { "h", .type = VALUE_INT },
        { "i", .type = VALUE_INT },
        { 0 }
    };

    register_arguments(arguments);
}

static void add_volume_twice(void)
{
    static Volume volume;

    fs_add_volume(&volume);
    fs_add_volume(&volume);
}

static void add_volume_late(void)
{
    static Volume volume;

    fs_init();
    drivers_start(only_quiet);
    fs_start();
    fs_add_volume(&volume);
}

/* ---- The resolver ---- */

static const Row database = { .type = ROW_DATABASE };

static void add_and_add(const char *first, const char *second)
{
    resolver_init();
    resolver_add(first, &database);
    resolver_add(second, &database);
}

static void path_twice(void) { add_and_add("/dev/one", "/dev/one"); }
static void path_inside(void) { add_and_add("/dev/one", "/dev/one/two"); }
static void path_above(void) { add_and_add("/dev/one", "/dev"); }
static void path_not_full(void) { add_and_add("/dev/one", "dev/two"); }
static void path_empty(void) { add_and_add("/dev/one", ""); }
static void path_root(void) { add_and_add("/dev/one", "/"); }
static void path_empty_name(void) { add_and_add("/dev/one", "/dev//two"); }
static void path_dot(void) { add_and_add("/dev/one", "/./two"); }
static void path_dots(void) { add_and_add("/dev/one", "/dev/.."); }
static void path_final_slash(void) { add_and_add("/dev/one", "/two/"); }

static void path_of_link(void)
{
    static const Row link = { .type = ROW_LINK };

    resolver_init();
    resolver_add("/bin", &link);
}

static void many_paths(void)
{
    static char paths[65][8];

    resolver_init();
    for (int i = 0; i < 65; i++) {
        snprintf(paths[i], sizeof paths[i], "/%d", i);
        resolver_add(paths[i], &database);
    }
}

static void many_folders(void)
{
    static char path[2 * 65 + 1];

    for (int i = 0; i < 65; i++)
        memcpy(path + 2 * i, "/a", 2);
    resolver_init();
    resolver_add(path, &database);
}

static void remove_nothing(void)
{
    resolver_init();
    resolver_add("/dev/one", &database);
    resolver_remove("/dev");
}

static void link_in_table(void)
{
    static const Row keys[] = { { "link", .type = ROW_LINK }, { 0 } };
    static const Row table = { .type = ROW_DATABASE, .keys = keys };
    Found found;

    resolver_init();
    resolver_add("/table", &table);
    resolver_find("/table/link", &found);
}

static Error give_nothing(int item, const char *name, Found *found)
{
    (void)item;
    (void)name;
    (void)found;
    return OK;
}

static void find_nothing(void)
{
    static const Row folder = { .type = ROW_DATABASE, .find = give_nothing };
    Found found;

    resolver_init();
    resolver_add("/folder", &folder);
    resolver_find("/folder/name/more", &found);
}

static const struct {
    const char *name;
    void (*run)(void);
} cases[] = {
    { "lock-twice", lock_twice },
    { "unlock-by-another", unlock_by_another },
    { "irq-lock-twice", irq_lock_twice },
    { "lock-inside", lock_inside },
    { "sleep-inside", sleep_inside },
    { "wake-inside", wake_inside },
    { "create-inside", create_inside },
    { "alloc-inside", alloc_inside },
    { "free-inside", free_inside },
    { "retry-in-drivers", retry_in_drivers },
    { "two-modules", two_modules },
    { "borrow-twice", borrow_twice },
    { "return-of-another", return_of_another },
    { "return-of-nobody", return_of_nobody },
    { "borrow-no-type", borrow_no_type },
    { "return-no-type", return_no_type },
    { "borrow-in-drivers", borrow_in_drivers },
    { "wrong-order", wrong_order },
    { "two-parts", two_parts },
    { "name-of-driver", name_of_driver },
    { "register-late", register_late },
    { "no-name", no_name },
    { "empty-name", empty_name },
    { "fail-driver", fail_driver },
    { "two-values", two_values },
    { "value-no-name", value_no_name },
    { "value-of-all", value_of_all },
    { "value-of-drivers", value_of_drivers },
    { "two-ways-to-change", two_ways_to_change },
    { "value-no-names", value_no_names },
    { "writable-text", writable_text },
    { "limits-of-text", limits_of_text },
    { "list-no-rows", list_no_rows },
    { "list-in-list", list_in_list },
    { "change-in-list", change_in_list },
    { "two-in-item", two_in_item },
    { "two-actions", two_actions },
    { "action-no-name", action_no_name },
    { "action-of-drivers", action_of_drivers },
    { "action-no-function", action_no_function },
    { "argument-list", argument_list },
    { "argument-time", argument_time },
    { "argument-no-name", argument_no_name },
    { "argument-no-names", argument_no_names },
    { "two-arguments", two_arguments },
    { "many-arguments", many_arguments },
    { "add-volume-twice", add_volume_twice },
    { "add-volume-late", add_volume_late },
    { "path-twice", path_twice },
    { "path-inside", path_inside },
    { "path-above", path_above },
    { "path-not-full", path_not_full },
    { "path-empty", path_empty },
    { "path-root", path_root },
    { "path-empty-name", path_empty_name },
    { "path-dot", path_dot },
    { "path-dots", path_dots },
    { "path-final-slash", path_final_slash },
    { "path-of-link", path_of_link },
    { "many-paths", many_paths },
    { "many-folders", many_folders },
    { "remove-nothing", remove_nothing },
    { "link-in-table", link_in_table },
    { "find-nothing", find_nothing },
};

void kernel_main(void)
{
    const char *wanted = getenv("TEST_CASE");

    lock_init(&plain);
    irq_lock_init(&irq);
    irq_lock_init(&other_irq);
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (wanted && strcmp(wanted, cases[i].name) == 0)
            cases[i].run();
    test_print("no such case, or the misuse wasn't noticed\n");
    test_exit(false);
}

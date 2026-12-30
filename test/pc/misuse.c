/* Misusing the interface must be a kernel crash on the PC: on the Nano it would hang or corrupt.
 * TEST_CASE says which misuse; test/pc/crashes.sh runs them all. */
#include <stdlib.h>

#include "block.h"
#include "driver.h"
#include "fs.h"
#include "fs/tree.h"
#include "kernel.h"
#include "resolver.h"
#include "settings.h"
#include "stream.h"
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
    .part = { .name = "test" }, .type = "disk", .start = retry_in_start, .stop = stop_nothing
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
    static DeviceEvents one = { .type = "disk" }, other = { .type = "disk" };

    events_register(&one);
    events_register(&other);
}

static DeviceEvents borrower = { .type = "disk" }, other_borrower = { .type = "disk" };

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
    static DeviceEvents none = { .type = NULL };

    devices_borrow(&none);
}

static void return_no_type(void)
{
    static DeviceEvents wrong = { .type = "" };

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

static void below_missing(void)
{
    static Driver above = { .part = { .name = "above" }, .uses = &driver };
    static Driver *const list[] = { &above, NULL };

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

static void add_tree_twice(void)
{
    static FileTree tree;

    fs_add_tree(&tree);
    fs_add_tree(&tree);
}

static void add_tree_late(void)
{
    static FileTree tree;

    resolver_init();
    fs_init();
    drivers_start(only_quiet);
    fs_start();
    fs_add_tree(&tree);
}

/* ---- The resolver ---- */

static Error open_nothing(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)instance;
    (void)inside;
    (void)how;
    (void)resource;
    return OK;
}

static Place *add(const char *type)
{
    return resolver_add(type, open_nothing, NULL);
}

static void add_bad_type(const char *type)
{
    resolver_init();
    add(type);
}

static void type_empty(void) { add_bad_type(""); }
static void type_with_slash(void) { add_bad_type("sd/data"); }
static void type_with_dot(void) { add_bad_type(".."); }
static void type_long(void) { add_bad_type("a type of more than thirty-two letters"); }

static void mount_twice(void)
{
    resolver_init();
    Place *card = add("card");
    resolver_mount(card, open_nothing, NULL);
    resolver_mount(card, open_nothing, NULL);
}

static void mount_not_device(void)
{
    resolver_init();
    resolver_mount(add("tmp"), open_nothing, NULL);
}

static void mount_taken(void)
{
    resolver_init();
    add("tmp");
    add("tmp");
    resolver_mount(add("tmp2"), open_nothing, NULL);
}

static void remove_twice(void)
{
    static Place *place;

    resolver_init();
    place = add("card");
    resolver_remove(place);
    resolver_remove(place);
}

static void open_gives_nothing(void)
{
    OpenResource *open;

    resolver_init();
    add("card");
    resolver_open("/dev/card/name", 0, &open);
}

static Error take_nothing(Resource *resource, const void *from, size_t size, size_t *written)
{
    (void)resource;
    (void)from;
    (void)size;
    (void)written;
    return OK;
}

static Error open_taking_nothing(void *instance, const char *inside, unsigned how,
                                 Resource **resource)
{
    static Resource stream = { .type = RESOURCE_STREAM, .write = take_nothing };

    (void)instance;
    (void)inside;
    (void)how;
    *resource = &stream;
    return OK;
}

static void write_takes_nothing(void)
{
    Stream *stream;

    resolver_init();
    resolver_add("card", open_taking_nothing, NULL);
    stream_open("/dev/card", OPEN_WRITE, &stream, 0);
    stream_write(stream, "", 0, NULL, 0); /* an empty message may be */
    stream_write(stream, "abc", 3, NULL, 0);
}

static Error take_less(Resource *resource, uint64_t position, const void *from, size_t size,
                       size_t *written)
{
    (void)resource;
    (void)position;
    (void)from;
    *written = size - 1;
    return OK;
}

static Error open_taking_less(void *instance, const char *inside, unsigned how,
                              Resource **resource)
{
    static Resource block = { .type = RESOURCE_BLOCK, .write_at = take_less };

    (void)instance;
    (void)inside;
    (void)how;
    *resource = &block;
    return OK;
}

static void write_takes_less(void)
{
    Block *block;

    resolver_init();
    resolver_add("card", open_taking_less, NULL);
    block_open("/dev/card", OPEN_WRITE, &block);
    block_write(block, 0, "abc", 3, NULL);
}

static Error map_nothing(Resource *resource, void **memory)
{
    (void)resource;
    (void)memory;
    return OK;
}

static Error size_of_nothing(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = 0;
    return OK;
}

static Error open_mapping_nothing(void *instance, const char *inside, unsigned how,
                                  Resource **resource)
{
    static Resource block = { .type = RESOURCE_BLOCK, .size = size_of_nothing, .map = map_nothing };

    (void)instance;
    (void)inside;
    (void)how;
    *resource = &block;
    return OK;
}

static void map_gives_nothing(void)
{
    Block *block;
    void *memory;

    resolver_init();
    resolver_add("card", open_mapping_nothing, NULL);
    block_open("/dev/card", OPEN_READ, &block);
    block_map(block, &memory);
}

static void change_bad_key(void)
{
    static Resource database = { .type = RESOURCE_DATABASE };

    resolver_init();
    resolver_changed(&database, "volume/~1");
    resolver_changed(&database, "volume/");
}

/* ---- Settings of modules ---- */

static void settings_int_early(void) { settings_int("audio/volume", 1); }
static void settings_bool_early(void) { settings_bool("audio/loud", true); }
static void settings_save_int_early(void) { settings_save_int("audio/volume", 1); }
static void settings_save_bool_early(void) { settings_save_bool("audio/loud", true); }
static void settings_save_text_early(void) { settings_save_text("audio/name", "x"); }

static void settings_text_early(void)
{
    char text[8];

    settings_text("audio/name", text, sizeof text, "");
}

static void nobody_ready(void)
{
}

static void settings_register_late(void)
{
    resolver_init();
    settings_init();
    settings_start();
    settings_register(nobody_ready);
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
    { "below-missing", below_missing },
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
    { "add-tree-twice", add_tree_twice },
    { "add-tree-late", add_tree_late },
    { "type-empty", type_empty },
    { "type-with-slash", type_with_slash },
    { "type-with-dot", type_with_dot },
    { "type-long", type_long },
    { "mount-twice", mount_twice },
    { "mount-not-device", mount_not_device },
    { "mount-taken", mount_taken },
    { "remove-twice", remove_twice },
    { "open-gives-nothing", open_gives_nothing },
    { "write-takes-nothing", write_takes_nothing },
    { "write-takes-less", write_takes_less },
    { "map-gives-nothing", map_gives_nothing },
    { "change-bad-key", change_bad_key },
    { "settings-int-early", settings_int_early },
    { "settings-bool-early", settings_bool_early },
    { "settings-text-early", settings_text_early },
    { "settings-save-int-early", settings_save_int_early },
    { "settings-save-bool-early", settings_save_bool_early },
    { "settings-save-text-early", settings_save_text_early },
    { "settings-register-late", settings_register_late },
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

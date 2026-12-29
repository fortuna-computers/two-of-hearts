/* /proc/12/settings: the priority of a program and its limit of memory. */
#include "process-tests.h"

#include "process/process_internal.h"

#define ROUNDS 2000

static void *file;
static size_t file_size;

/* Paths of the last one that was started. */
static char folder[32], settings[48];

static int start(void)
{
    int number = 0;

    CHECK(process_start_file("sleep", file, file_size, NULL, NULL, NULL, &number) == CODE_OK);
    snprintf(folder, sizeof folder, "/proc/%d", number);
    snprintf(settings, sizeof settings, "/proc/%d/settings", number);
    return number;
}

/* What the thread of the program has. */
static int priority_of(int number)
{
    ThreadInfo info = { 0 };
    Process *process = process_use(number);

    CHECK(process && thread_info(process->main.thread, &info));
    process_leave(process);
    return info.priority;
}

static Error set_priority(const char *text)
{
    return update(settings, (DbChange[]){ { .action = DB_SET, .key = "priority",
                                            .value = { .type = DB_TEXT, .text = (char *)text } },
                                          { 0 } });
}

static bool are(const char *priority, int64_t limit)
{
    Database *db = open_db(settings, OPEN_READ);
    bool same = text_is(db, "priority", priority) && int_of(db, "memory_limit") == limit;

    CHECK(db_close(db) == OK);
    return same;
}

static void test_values(void)
{
    static const struct {
        const char *text;
        int priority;
    } all[] = { { "low", PRIORITY_PROGRAM_LOW }, { "high", PRIORITY_PROGRAM_HIGH },
                { "normal", PRIORITY_PROGRAM_NORMAL } };
    int number = start();

    CHECK(PRIORITY_PROGRAM_HIGH < PRIORITY_LOW);
    CHECK(strcmp(names_in(settings), "priority memory_limit ") == 0);
    CHECK(are("normal", 0) && priority_of(number) == PRIORITY_PROGRAM_NORMAL);
    for (size_t i = 0; i < 3; i++) {
        CHECK(set_priority(all[i].text) == OK);
        CHECK(are(all[i].text, 0) && priority_of(number) == all[i].priority);
    }

    /* Through the calls, both at once. Less than it uses already is fine. */
    Database *db = open_db(settings, OPEN_WRITE);
    CHECK(db_set_text(db, "priority", "low") == OK && db_set_int(db, "memory_limit", 1) == OK);
    CHECK(are("normal", 0));
    CHECK(db_flush(db) == OK && are("low", 1));
    CHECK(db_set_int(db, "memory_limit", INT64_MAX) == OK && db_flush(db) == OK);
    CHECK(are("low", INT64_MAX) && type_error(db, "x") == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);

    db = open_db(folder, OPEN_READ);
    CHECK(text_is(db, "settings/type", "database"));
    CHECK(db_close(db) == OK);
    CHECK(open_error(settings, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    process_end(number);
    wait_programs(0);
}

static void test_refused(void)
{
    const DbChange high = { .action = DB_SET, .key = "priority",
                            .value = { .type = DB_TEXT, .text = "high" } };
    const struct {
        DbChange change;
        Error error;
    } wrong[] = {
        { { DB_SET, .key = "priority", .value = { .type = DB_TEXT, .text = "" } }, ERROR_BAD_REQUEST },
        { { DB_SET, .key = "priority", .value = { .type = DB_TEXT, .text = "High" } }, ERROR_BAD_REQUEST },
        { { DB_SET, .key = "priority", .value = { .type = DB_INT, .integer = 1 } }, ERROR_BAD_REQUEST },
        { { DB_SET, .key = "memory_limit", .value = { .type = DB_INT, .integer = -1 } }, ERROR_BAD_REQUEST },
        { { DB_SET, .key = "memory_limit", .value = { .type = DB_TEXT, .text = "1" } }, ERROR_BAD_REQUEST },
        { { DB_SET, .key = "x", .value = { .type = DB_INT } }, ERROR_NOT_SUPPORTED },
        { { DB_REMOVE, .key = "priority" }, ERROR_NOT_SUPPORTED },
        { { DB_MOVE, .key = "priority", .new_key = "x" }, ERROR_NOT_SUPPORTED },
        { { DB_COMMENT, .key = "priority" }, ERROR_NOT_SUPPORTED },
    };
    int number = start();

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(update(settings, (DbChange[]){ high, wrong[i].change, { 0 } }) == wrong[i].error);
    CHECK(are("normal", 0) && priority_of(number) == PRIORITY_PROGRAM_NORMAL);
    process_end(number);
    wait_programs(0);
}

/* It starts with its own, whatever its parent has. */
static void test_child(void)
{
    int parent = start(), child = 0;
    const NewProcess new = { .name = "child", .path = "", .parent = parent, .file = file,
                             .size = file_size };

    CHECK(set_priority("high") == OK);
    CHECK(process_load(&new, &child) == CODE_OK);
    snprintf(settings, sizeof settings, "/proc/%d/settings", child);
    CHECK(are("normal", 0) && priority_of(child) == PRIORITY_PROGRAM_NORMAL);
    process_end(parent);
    process_end(child);
    wait_programs(0);
}

static void test_gone(void)
{
    int number = start();
    int64_t limit;

    Database *db = open_db(settings, OPEN_WRITE);
    CHECK(db_set_int(db, "memory_limit", 5) == OK);
    process_end(number);
    wait_programs(0);
    CHECK(db_flush(db) == ERROR_GONE);
    db_undo(db);
    CHECK(db_get_int(db, "memory_limit", &limit) == ERROR_GONE);
    CHECK(db_close(db) == OK);
}

/* ---- Changed while the programs end ---- */

static atomic_int newest;
static atomic_bool changing;

static void change_always(void *arg)
{
    bool high = false;
    int number;

    (void)arg;
    while ((number = atomic_load(&newest)) >= 0) {
        Process *process = number ? process_use(number) : NULL;

        if (process) {
            high = !high;
            process_change_settings(process, &(ProcessSettings){
                high ? PRIORITY_PROGRAM_HIGH : PRIORITY_PROGRAM_LOW, -1 });
            process_leave(process);
        } else {
            thread_sleep(1);
        }
    }
    atomic_store(&changing, false);
}

static void test_many(void)
{
    atomic_store(&changing, true);
    CHECK(thread_create("change", change_always, NULL, 8 * KB, PRIORITY_PROGRAM_NORMAL));
    for (int i = 0; i < ROUNDS; i++) {
        int number = start();

        atomic_store(&newest, number);
        process_end(number);
        WAIT_SOON(processes_list(NULL, 0) < 8);
    }
    atomic_store(&newest, -1);
    WAIT_SOON(!atomic_load(&changing));
    CHECK(!atomic_load(&changing));
    wait_programs(0);
}

void kernel_main(void)
{
    processes_init();
    file = program_file("sleep-forever", &file_size); /* on the board this registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    process_folder_init();

    test_values();
    test_refused();
    test_child();
    test_gone();
    test_many();
    test_end();
}

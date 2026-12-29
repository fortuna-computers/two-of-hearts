/* /proc: what it lists, what `info` tells, and ending programs by removing their folders. */
#include "database-values.h"

#include "block.h"
#include "clock.h"
#include "log.h"
#include "platform_limits.h"
#include "process/process_internal.h"
#include "ramdisk.h"

#define KB 1024
#define MOST_LISTED 8
#define ROUNDS 1000
#define READERS 4

/* ---- Programs ---- */

static void *files[4];
static size_t sizes[4];
#ifdef __SANITIZE_THREAD__ /* a signal then waits for the program's next call, which never comes in "stuck" */
#define STUCK_PROGRAM "call-loop"
#else
#define STUCK_PROGRAM "stuck"
#endif
static const char *const programs[] = { "sleep-forever", STUCK_PROGRAM, "answer", "start-other" };
enum { SLEEPS, STUCK, ANSWER, START_OTHER };

static atomic_int stopped_count, ended_count;
static atomic_bool event_waits; /* the ended events don't return meanwhile */
static atomic_int in_event;

static void on_end(int number, const ProcessEnd *end, void *arg)
{
    (void)number;
    (void)arg;
    if (end->reason == PROCESS_STOPPED)
        atomic_fetch_add(&stopped_count, 1);
    atomic_fetch_add(&in_event, 1);
    while (atomic_load(&event_waits))
        thread_sleep(1);
    atomic_fetch_sub(&in_event, 1);
    atomic_fetch_add(&ended_count, 1);
}

static int start_with(int program, const char *name, const ProcessArguments *arguments)
{
    int number = 0;
    CodeStatus status = process_start_file(name, files[program], sizes[program], arguments, on_end,
                                           NULL, &number);

    CHECK(status == CODE_OK && number > 0);
    if (status != CODE_OK)
        test_end();
    return number;
}

static int start(int program)
{
    return start_with(program, programs[program], NULL);
}

static void wait_programs(size_t count)
{
    WAIT_SOON(processes_list(NULL, 0) == count);
    CHECK(processes_list(NULL, 0) == count);
}

/* ---- Help ---- */

/* Each call has its own, up to four. Only for the thread of the test. */
static const char *path_of(int number, const char *inside)
{
    static char paths[4][48];
    static int last;

    last = (last + 1) % 4;
    snprintf(paths[last], sizeof paths[last], "/proc/%d%s", number, inside);
    return paths[last];
}

static const char *key_of(int number, const char *field)
{
    return path_of(number, field) + strlen("/proc/");
}

static Error open_error(const char *path, unsigned how)
{
    OpenResource *open;
    Error e = resolver_open(path, how, &open);

    if (e == OK)
        resolver_close(open);
    return e;
}

/* The names in a folder or database, with a space after each. */
static const char *names_in(const char *path)
{
    static char all[512];
    char name[64], text[64];
    Database *db = open_db(path, OPEN_READ);
    Keys *keys;
    DbValue value = { .text = text, .text_size = sizeof text };

    all[0] = '\0';
    CHECK(db_keys_start(db, "", &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK) {
        strncat(all, name, sizeof all - strlen(all) - 1);
        strncat(all, " ", sizeof all - strlen(all) - 1);
        value.text_size = sizeof text;
    }
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
    return all;
}

static bool state_is(int number, const char *state)
{
    Database *db = NULL;
    bool same = db_open(path_of(number, "/info"), OPEN_READ, &db, NULL, 0) == OK &&
                text_is(db, "state", state);

    if (db)
        CHECK(db_close(db) == OK);
    return same;
}

/* The answer of the flush. */
static Error remove_numbers(const int *numbers, int count)
{
    Database *db = open_db("/proc", OPEN_WRITE);

    for (int i = 0; i < count; i++)
        CHECK(db_remove(db, key_of(numbers[i], "")) == OK);
    Error e = db_flush(db);
    if (e != OK)
        db_undo(db);
    CHECK(db_close(db) == OK);
    return e;
}

static Error remove_number(int number)
{
    return remove_numbers(&number, 1);
}

/* What the module itself answers, without what the calls of databases check. */
static Error update(const char *path, const DbChange *changes)
{
    OpenResource *open;
    Resource *resource;

    CHECK(resolver_open(path, OPEN_WRITE, &open) == OK);
    CHECK(resolver_begin(open, &resource) == OK);
    Error e = resource->update(resource, changes);
    resolver_end(open);
    resolver_close(open);
    return e;
}

static void do_nothing(void *arg)
{
    (void)arg;
}

/* On the board, the memory of the threads that ended comes back only when another is created. */
static size_t free_memory(void)
{
    CHECK(thread_create("nothing", do_nothing, NULL, 4 * KB, PRIORITY_NORMAL));
    thread_sleep(2);
    return mem_free_size();
}

/* Once no thread is ending any more, so that it stays the same. */
static size_t settled_memory(void)
{
    size_t free = 0;

    for (int same = 0; same < 10; same++) {
        size_t now = free_memory();

        if (now != free)
            same = 0;
        free = now;
    }
    return free;
}

static void check_memory(size_t before)
{
    size_t free;

    WAIT_SOON((free = free_memory()) >= before);
    CHECK(free >= before);
}

/* ---- What is there ---- */

static void test_empty(void)
{
    static const char *const wrong[] = {
        "/proc/1", "/proc/0", "/proc/01", "/proc/-1", "/proc/+1", "/proc/2147483648",
        "/proc/99999999999999999999", "/proc/x", "/proc/1x", "/proc/info",
    };

    CHECK(strcmp(names_in("/proc"), "") == 0);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(open_error(wrong[i], OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/proc/x", OPEN_WRITE | OPEN_CREATE) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/proc", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
}

static void test_names(void)
{
    static const char *const wrong[] = { "x", "/inf", "/infos", "/info/name", "/x/info" };
    int a = start(SLEEPS), b = start(STUCK), c = start(SLEEPS);
    char expected[64], date[DATE_SIZE], zero[32];
    Details details;

    snprintf(expected, sizeof expected, "%d %d %d ", a, b, c);
    CHECK(strcmp(names_in("/proc"), expected) == 0);
    CHECK(strcmp(names_in(path_of(b, "")), "info ") == 0);
    CHECK(strcmp(names_in(path_of(b, "/info")), "name path state memory parent cpu ") == 0);
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(open_error(path_of(a, wrong[i]), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    snprintf(zero, sizeof zero, "/proc/0%d", a);
    CHECK(open_error(zero, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(path_of(a, "/info"), OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);

    folder_date_to_text(clock_now(), date); /* without a clock it is always the same */
    Database *db = open_db("/proc", OPEN_READ);
    CHECK(text_is(db, key_of(a, "/type"), "folder"));
    CHECK(text_is(db, key_of(a, "/date"), date));
    CHECK(type_is(db, key_of(a, "/read_only"), DB_BOOL));
    CHECK(type_error(db, key_of(a, "/size")) == ERROR_NOT_FOUND);
    CHECK(type_error(db, key_of(c + 1, "")) == ERROR_NOT_FOUND);
    CHECK(type_error(db, zero + strlen("/proc/")) == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);

    db = open_db(path_of(a, ""), OPEN_READ);
    CHECK(text_is(db, "info/type", "database"));
    CHECK(text_is(db, "info/date", date));
    CHECK(type_error(db, "info/size") == ERROR_NOT_FOUND);
    CHECK(type_error(db, "info/name") == ERROR_NOT_FOUND);
    CHECK(db_info(db, &details) == OK && details.type == RESOURCE_FOLDER);
    CHECK(details.changed == clock_now());
    CHECK(db_close(db) == OK);

    CHECK(remove_numbers((int[]){ a, b, c }, 3) == OK);
    wait_programs(0);
}

static void test_info(void)
{
    /* Its 31st byte is in the middle of a character. */
    const char *name = "a program with a very long namé.prog";
    int number = start_with(SLEEPS, name, NULL);
    Database *db = open_db(path_of(number, "/info"), OPEN_READ);
    int64_t cpu = -5;

    CHECK(text_is(db, "name", "a program with a very long nam"));
    CHECK(text_is(db, "path", ""));
    CHECK(text_is(db, "state", "running"));
    CHECK(int_of(db, "parent") == 0);
    CHECK(int_of(db, "memory") > PROGRAM_STACK_SIZE);
    CHECK(int_of(db, "memory") < 2 * PROGRAM_STACK_SIZE);
    CHECK(db_get_int(db, "cpu", &cpu) == OK && cpu >= 0 && cpu < 60000);
    CHECK(type_error(db, "x") == ERROR_NOT_FOUND);
    CHECK(type_error(db, "name/x") == ERROR_NOT_FOUND);
    CHECK(type_is(db, "", DB_OBJECT));
    CHECK(db_set_text(db, "name", "x") == ERROR_FILE_READ_ONLY);
    CHECK(db_close(db) == OK);
    CHECK(remove_number(number) == OK);
    wait_programs(0);

    /* The time of a program that works goes on. */
    number = start(STUCK);
    db = open_db(path_of(number, "/info"), OPEN_READ);
    WAIT_SOON(int_of(db, "cpu") >= 20);
    CHECK(int_of(db, "cpu") >= 20);
    CHECK(db_close(db) == OK);
    CHECK(remove_number(number) == OK);
    wait_programs(0);
}

/* A program that was started by its path, and its parent. */
static void test_parent(void)
{
    const char *args[] = { "sleep", NULL };
    ProcessDescription d = { .path = "/tmp/sleep.prog", .args = args };
    int parent = start(SLEEPS), child = 0;

    CHECK(process_start_from(parent, &d, &child) == OK);
    Database *db = open_db(path_of(child, "/info"), OPEN_READ);
    CHECK(text_is(db, "name", "sleep"));
    CHECK(text_is(db, "path", "/tmp/sleep.prog"));
    CHECK(int_of(db, "parent") == parent);
    CHECK(remove_number(parent) == OK);
    wait_programs(1);
    CHECK(int_of(db, "parent") == 0);
    CHECK(db_close(db) == OK);
    CHECK(remove_number(child) == OK);
    wait_programs(0);
}

/* ---- Changing ---- */

static void test_refused(void)
{
    int a = start(SLEEPS), b = start(SLEEPS);
    char first[16], second[16], inside[24];
    const DbChange remove = { .action = DB_REMOVE, .key = first };

    snprintf(first, sizeof first, "%d", a);
    snprintf(second, sizeof second, "%d", b);
    snprintf(inside, sizeof inside, "%d/info", b);
    const DbChange wrong[] = {
        { .action = DB_REMOVE, .key = inside },
        { .action = DB_SET, .key = second, .value.type = DB_OBJECT },
        { .action = DB_SET, .key = "new", .value.type = DB_OBJECT },
        { .action = DB_COMMENT, .key = second },
        { .action = DB_MOVE, .key = second, .new_key = "7" },
    };
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(update("/proc", (DbChange[]){ remove, wrong[i], { 0 } }) == ERROR_NOT_SUPPORTED);

    static const char *const missing[] = { "0", "01", "-1", "x", "2147483647", "2147483648" };
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        const DbChange change = { .action = DB_REMOVE, .key = missing[i] };

        CHECK(update("/proc", (DbChange[]){ remove, change, { 0 } }) == ERROR_FILE_NOT_FOUND);
    }
    CHECK(update(path_of(a, ""), (DbChange[]){ { .action = DB_REMOVE, .key = "info" }, { 0 } }) ==
          ERROR_NOT_SUPPORTED);

    /* The same through the calls. */
    Database *db = open_db(path_of(a, ""), OPEN_WRITE);
    CHECK(db_set_empty(db, "new", DB_OBJECT) == OK && db_flush(db) == ERROR_NOT_SUPPORTED);
    db_undo(db);
    CHECK(db_close(db) == OK);
    db = open_db("/proc", OPEN_WRITE);
    CHECK(db_remove(db, key_of(b + 1, "")) == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);

    CHECK(state_is(a, "running") && state_is(b, "running")); /* nobody was ended */
    CHECK(remove_numbers((int[]){ a, b }, 2) == OK);
    wait_programs(0);
}

static void test_removed(void)
{
    int before = atomic_load(&stopped_count);
    int a = start(SLEEPS), b = start(STUCK), c = start(SLEEPS);

    processes_pause();
    CHECK(state_is(a, "paused") && state_is(b, "paused"));
    int d = start(STUCK); /* it is paused from the start */
    CHECK(state_is(d, "paused"));
    CHECK(remove_numbers((int[]){ b, d }, 2) == OK);
    wait_programs(2);
    processes_resume();
    CHECK(state_is(a, "running") && state_is(c, "running"));

    atomic_store(&event_waits, true);
    CHECK(remove_number(a) == OK);
    CHECK(state_is(a, "ending"));
    CHECK(remove_number(a) == OK); /* it is still listed */
    WAIT_SOON(atomic_load(&in_event) == 1);
    CHECK(state_is(a, "ending"));
    CHECK(remove_number(a) == OK);
    CHECK(state_is(c, "running"));
    atomic_store(&event_waits, false);
    wait_programs(1);
    CHECK(open_error(path_of(a, ""), OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(remove_number(c) == OK);
    wait_programs(0);
    CHECK(atomic_load(&stopped_count) == before + 4);

    /* One that ends by itself is ending too. */
    atomic_store(&event_waits, true);
    a = start(ANSWER);
    WAIT_SOON(atomic_load(&in_event) == 1);
    CHECK(state_is(a, "ending"));
    CHECK(remove_number(a) == OK);
    atomic_store(&event_waits, false);
    wait_programs(0);
    CHECK(atomic_load(&stopped_count) == before + 4);
}

/* ---- A program that removes its own folder: in the call that reads this file, it is the program's
 * thread that does it ---- */

static atomic_bool removed_itself;

static Error read_own(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    const Process *self = process_self();

    (void)resource;
    (void)position;
    CHECK(self != NULL);
    if (self) {
        char key[16];
        Database *db = open_db("/proc", OPEN_WRITE);

        snprintf(key, sizeof key, "%d", self->number);
        CHECK(db_remove(db, key) == OK && db_flush(db) == OK && db_close(db) == OK);
        CHECK(atomic_load(&self->ending));
        atomic_store(&removed_itself, true);
    }
    memset(to, 0, size);
    *got = size;
    return OK;
}

static Error size_of_own(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = 4 * KB;
    return OK;
}

static Error open_own(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource file = { .type = RESOURCE_FILE, .read_at = read_own, .size = size_of_own };

    (void)instance, (void)inside, (void)how;
    *resource = &file;
    return OK;
}

static void test_removes_itself(void)
{
    const char *args[] = { "start-other", "/dev/own", "child", NULL };
    int before = atomic_load(&stopped_count);

    start_with(START_OTHER, "start-other", &(ProcessArguments){ .args = args });
    wait_programs(0);
    CHECK(atomic_load(&removed_itself));
    CHECK(atomic_load(&stopped_count) == before + 1);
}

/* ---- Open while it ends ---- */

static void test_open_while_ending(void)
{
    size_t before = settled_memory();
    int number = start(SLEEPS);
    Database *info = open_db(path_of(number, "/info"), OPEN_READ);
    Database *again = open_db(path_of(number, "/info"), OPEN_READ);
    Database *folder = open_db(path_of(number, ""), OPEN_WRITE);
    char name[32];
    Keys *keys;
    DbValue value = { 0 };
    Details details;
    int64_t parent;

    CHECK(remove_number(number) == OK);
    wait_programs(0);
    CHECK(type_error(info, "name") == ERROR_GONE);
    CHECK(type_error(info, "x") == ERROR_GONE);
    CHECK(db_get_int(again, "parent", &parent) == ERROR_GONE);
    CHECK(db_get_int(again, "cpu", &parent) == ERROR_GONE);
    CHECK(type_error(folder, "info") == ERROR_GONE);
    Error e = db_keys_start(info, "", &keys);
    CHECK(e == ERROR_GONE);
    if (e == OK)
        db_keys_end(keys);
    e = db_keys_start(folder, "", &keys);
    CHECK(e == ERROR_GONE);
    if (e == OK) {
        CHECK(db_keys_next(keys, name, sizeof name, &value) == ERROR_GONE);
        db_keys_end(keys);
    }
    CHECK(db_info(folder, &details) == OK && details.type == RESOURCE_FOLDER);
    CHECK(open_error(path_of(number, "/info"), OPEN_READ) == ERROR_FILE_NOT_FOUND);

    int other = start(SLEEPS); /* its memory may be where the first one's was, if that was freed */
    CHECK(type_error(info, "name") == ERROR_GONE && state_is(other, "running"));
    CHECK(db_close(info) == OK && db_close(again) == OK && db_close(folder) == OK);
    CHECK(remove_number(other) == OK);
    wait_programs(0);
    check_memory(before);
}

static bool is_logged(const char *text)
{
    static char newest[1024];

    newest[log_read(newest, sizeof newest - 1)] = '\0';
    return strstr(newest, text);
}

static void wait_logged(const char *text)
{
    WAIT_SOON(is_logged(text));
    CHECK(is_logged(text));
}

/* The numbers begin again only after 2,147,483,647 programs, so the test gives one twice by hand. */
static void test_same_number(void)
{
    int first = start(SLEEPS);
    Database *old = open_db(path_of(first, "/info"), OPEN_READ);

    CHECK(remove_number(first) == OK);
    wait_programs(0);
    int second = start_with(SLEEPS, "second", NULL);
    Process *process = process_use(second);
    CHECK(process != NULL);
    if (!process)
        test_end();
    wait_logged(" second: sleeping\n"); /* it has read its number */
    process->number = first;           /* nobody else looks now */
    Database *new = open_db(path_of(first, "/info"), OPEN_READ);
    CHECK(text_is(new, "name", "second"));
    CHECK(type_error(old, "name") == ERROR_GONE);
    CHECK(db_close(old) == OK);
    CHECK(text_is(new, "name", "second"));
    CHECK(db_close(new) == OK);
    process->number = second;
    process_leave(process);
    CHECK(remove_number(second) == OK);
    wait_programs(0);
}

/* ---- Many threads ---- */

static atomic_bool readers_stop;
static atomic_int readers_running, reads;

/* Reads all of /proc: each value is right, or its program has just ended. */
static void read_all(void *arg)
{
    char name[16], path[40], text[40];

    (void)arg;
    while (!atomic_load(&readers_stop)) {
        Database *all, *info;
        Keys *keys;
        DbValue value = { 0 };
        int64_t memory;

        CHECK(db_open("/proc", OPEN_READ, &all, NULL, 0) == OK);
        CHECK(db_keys_start(all, "", &keys) == OK);
        while (db_keys_next(keys, name, sizeof name, &value) == OK) {
            snprintf(path, sizeof path, "/proc/%s/info", name);
            Error e = db_open(path, OPEN_READ, &info, NULL, 0);
            CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
            if (e != OK)
                continue;
            e = db_get_text(info, "name", text, sizeof text, NULL);
            CHECK((e == OK && strcmp(text, "answer") == 0) || e == ERROR_GONE);
            e = db_get_int(info, "memory", &memory);
            CHECK((e == OK && memory > PROGRAM_STACK_SIZE) || e == ERROR_GONE);
            e = db_get_int(info, "cpu", &memory);
            CHECK(e == OK || e == ERROR_GONE);
            CHECK(db_close(info) == OK);
            atomic_fetch_add(&reads, 1);
        }
        db_keys_end(keys);
        CHECK(db_close(all) == OK);
        thread_sleep(0);
    }
    atomic_fetch_sub(&readers_running, 1);
}

static void test_many(void)
{
    size_t before = settled_memory();
    int first = atomic_load(&ended_count);

    atomic_store(&readers_running, READERS);
    for (int i = 0; i < READERS; i++)
        CHECK(thread_create("reader", read_all, NULL, 16 * KB, PRIORITY_NORMAL));
    for (int i = 0; i < ROUNDS; i++) {
        int number = start(ANSWER);

        if (i % 2) { /* some are gone by then */
            const DbChange change = { .action = DB_REMOVE, .key = key_of(number, "") };
            Error e = update("/proc", (DbChange[]){ change, { 0 } });

            CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        }
        WAIT_SOON(processes_list(NULL, 0) < MOST_LISTED);
    }
    wait_programs(0);
    atomic_store(&readers_stop, true);
    WAIT_SOON(atomic_load(&readers_running) == 0);
    CHECK(atomic_load(&readers_running) == 0);
    CHECK(atomic_load(&ended_count) == first + ROUNDS);
    CHECK(atomic_load(&reads) > 0);
    check_memory(before);
}

void kernel_main(void)
{
    Block *file;

    processes_init();
    for (size_t i = 0; i < sizeof programs / sizeof programs[0]; i++)
        files[i] = program_file(programs[i], &sizes[i]); /* on the board this registers the resolver and /rom */
#ifndef ESP_PLATFORM
    resolver_init();
#endif
    ramdisk_init();
    process_folder_init();
    CHECK(resolver_add("own", open_own, NULL));
    CHECK(block_open("/tmp/sleep.prog", OPEN_WRITE | OPEN_CREATE, &file) == OK);
    CHECK(block_write(file, 0, files[SLEEPS], sizes[SLEEPS], NULL) == OK && block_close(file) == OK);

    test_empty();
    test_names();
    test_info();
    test_parent();
    test_refused();
    test_removed();
    test_removes_itself();
    test_open_while_ending();
    test_same_number();
    test_many();
    test_end();
}

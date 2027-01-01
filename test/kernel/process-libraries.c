/* The libraries that the kernel finds for a program, in /rom/lib and /sd/lib. The names that a file needs are
 * changed in its bytes, which gives all the wrong and long lists without a file for each. */
#include "program-tests.h"

#include "block.h"
#include "fs.h"
#include "memory-cards.h"
#include "process/process_internal.h"

#define ONE "/tmp/one.prog"
#define LINKS "/tmp/links.prog"
#define MOST 16

/* ---- A file whose reads wait, or fail ---- */

static atomic_bool slow_waits;
static atomic_int slow_reads;
static atomic_ullong slow_size;
static _Atomic Error slow_error;

static Error slow_read_at(Resource *resource, uint64_t position, void *to, size_t size, size_t *got)
{
    (void)resource, (void)position;
    atomic_fetch_add(&slow_reads, 1);
    while (atomic_load(&slow_waits))
        thread_sleep(1);
    memset(to, 'x', size);
    *got = size;
    return atomic_load(&slow_error);
}

static Error slow_get_size(Resource *resource, uint64_t *size)
{
    (void)resource;
    *size = atomic_load(&slow_size);
    return OK;
}

static Error open_slow(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource file = { .type = RESOURCE_FILE, .read_at = slow_read_at, .size = slow_get_size };

    (void)instance, (void)inside, (void)how;
    *resource = &file;
    return OK;
}

/* ---- Files ---- */

static void put(const char *path, const void *content, size_t size)
{
    Block *block;

    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK && block);
    if (!block)
        test_end();
    CHECK(block_write(block, 0, content, size, NULL) == OK && block_close(block) == OK);
}

static void remove_library(const char *name)
{
    Database *folder = open_db("/sd/lib", OPEN_WRITE);

    CHECK(db_remove(folder, name) == OK && db_close(folder) == OK);
}

/* Another name, not longer, in place of this one. */
static void rename_need(char *file, size_t size, const char *from, const char *to)
{
    const size_t length = strlen(from) + 1;
    int found = 0;

    CHECK(strlen(to) < length);
    for (size_t at = 0; at + length <= size; at++)
        if (memcmp(file + at, from, length) == 0) {
            memset(file + at, 0, length);
            memcpy(file + at, to, strlen(to));
            found++;
        }
    CHECK(found > 0);
}

/* A library of test/libraries at this path. from can be NULL. */
static void put_library(const char *path, const char *name, const char *from, const char *to)
{
    size_t size;
    char *file = library_file(name, &size);

    if (from)
        rename_need(file, size, from, to);
    put(path, file, size);
    mem_free(file);
}

/* use-one, in ONE, needing this in place of user-test.1. */
static void put_one(const char *needs)
{
    size_t size;
    char *file = program_file("use-one", &size);

    rename_need(file, size, "user-test.1", needs);
    put(ONE, file, size);
    mem_free(file);
}

/* ---- Programs ---- */

static Error start_path(const char *path, int *number)
{
    const char *args[] = { "one", NULL };

    return process_start_from(0, &(ProcessDescription){ .path = path, .args = args }, number);
}

/* ONE, needing this, doesn't start, and the log says why: what comes after "cannot start one: ". */
static void check_refused(const char *needs, const char *why)
{
    char line[200];
    int number = -1;

    put_one(needs);
    snprintf(line, sizeof line, " program: ERROR: cannot start one: %s\n", why);
    int before = logged_times(line);
    CHECK(start_path(ONE, &number) == ERROR_NO_LIBRARY && number == -1);
    CHECK(logged_times(line) == before + 1);
    if (logged_times(line) != before + 1)
        log_error("test", "not in the log: %s", why);
}

/* ONE, needing this, works. Its result, 7, is seen with process_start_file. */
static void check_one(const char *needs)
{
    Started s;
    size_t size;
    char *file = program_file("use-one", &size);

    rename_need(file, size, "user-test.1", needs);
    s = (Started){ 0 };
    CHECK(process_start_file("one", file, size, NULL, on_end, &s, &s.number) == CODE_OK);
    mem_free(file);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == 7);
    wait_programs(0);
}

static const char *info_of(int number)
{
    static char path[40];

    snprintf(path, sizeof path, "/proc/%d/info", number);
    return path;
}

/* ---- The tests ---- */

static void test_info(void)
{
    static const char *const expected[] = { "/sd/lib/base.1", "/sd/lib/links.1", "/sd/lib/again.1" };
    char key[32], name[32], text[32];
    Started s;
    DbType type;
    DbValue value = { .text = text };
    Keys *keys;

    start_waiting(&s, "w", "", "");
    Database *info = open_db(info_of(s.number), OPEN_READ);
    CHECK(db_get_type(info, "libraries", &type) == OK && type == DB_LIST);
    for (int i = 0; i < 3; i++) {
        snprintf(key, sizeof key, "libraries/%d", i);
        CHECK(text_is(info, key, expected[i]));
    }
    CHECK(db_get_type(info, "libraries/3", &type) == ERROR_NOT_FOUND);
    CHECK(db_get_type(info, "libraries/00", &type) == ERROR_NOT_FOUND);
    CHECK(db_get_type(info, "libraries/x", &type) == ERROR_NOT_FOUND);
    CHECK(db_keys_start(info, "libraries", &keys) == OK);
    for (int i = 0; i < 3; i++) {
        value.text_size = sizeof text;
        CHECK(db_keys_next(keys, name, sizeof name, &value) == OK && name[0] == '0' + i);
        CHECK(strcmp(text, expected[i]) == 0);
    }
    CHECK(db_keys_next(keys, name, sizeof name, &value) == ERROR_KEYS_END);
    db_keys_end(keys);
    CHECK(db_close(info) == OK && process_end(s.number) == OK);
    wait_end(&s);
    wait_programs(0);
}

static void test_started(void)
{
    int checked = logged_times(": checked\n");

    check_works("c", "", "");
    check_works("s", LINKS, "c");
    wait_programs(0);
    CHECK(logged_times(": checked\n") == checked + 2);
}

/* Until the process has so many libraries. */
static bool comes_to_have(int number, size_t count)
{
    Process *process = process_use(number);

    if (!process)
        return false;
    WAIT_SOON(process_library_count(process) == count);
    bool has = process_library_count(process) == count;
    process_leave(process);
    return has;
}

static void test_replaced(void)
{
    Started s;

    start_program(&s, "r", "/tmp/sleep-forever.prog", "");
    CHECK(comes_to_have(s.number, 0));
    CHECK(process_end(s.number) == OK);
    wait_end(&s);

    /* replace.prog with "x" turns into this path, with the letter "c". */
    size_t size;
    void *file = program_file("use-links", &size);
    put("/tmp/other name.prog", file, size);
    mem_free(file);
    int checked = logged_times(": checked\n");
    start_program(&s, "r", "/tmp/replace.prog", "x");
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == 0);
    CHECK(logged_times(": checked\n") == checked + 1);

    /* One that isn't started changes nothing. */
    put_one("none.1");
    start_program(&s, "r", ONE, "");
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_FINISHED && s.end.result == ERROR_NO_LIBRARY);
    wait_programs(0);
}

static void test_paths(void)
{
    check_one("user-test.1");
    put_library("/tmp/q.1", "user-test.1", NULL, NULL);
    check_one("/tmp/q.1");

    /* The same library by its name and by its path. */
    size_t size;
    char *file = library_file("chain.1", &size);
    rename_need(file, size, "user-test.1", "/sd/lib/q.1");
    rename_need(file, size, "base.1", "q.1");
    put("/sd/lib/two.1", file, size);
    mem_free(file);
    put_library("/sd/lib/q.1", "user-test.1", NULL, NULL);
    check_one("two.1");
    remove_library("two.1");
    remove_library("q.1");
}

static void test_wrong(void)
{
    size_t size;
    char *file = library_file("user-test.1", &size);

    put("/sd/lib/cut.1", file, 600);
    put("/sd/lib/empty.1", "", 0);
    file[18] = 40; /* e_machine: ARM, of 32 bits */
    file[19] = 0;
    put("/sd/lib/other.1", file, size);
    mem_free(file);
    file = program_file("use-one", &size);
    put("/sd/lib/program.1", file, size);
    mem_free(file);

    check_refused("none.1", "no library none.1, which it needs");
    check_refused("/tmp/none", "no library /tmp/none, which it needs");
    check_refused("a/b", "a/b, which it needs: bad name");
    check_refused("", ", which it needs: bad name");
    check_refused("/tmp", "/tmp, which it needs: is not a file");
    check_refused("cut.1", "cut.1, which it needs: is damaged");
    check_refused("empty.1", "empty.1, which it needs: is damaged");
    check_refused("other.1", "other.1, which it needs: is for another platform");
    check_refused("program.1", "program.1, which it needs: is a program, not a library");
    atomic_store(&slow_size, KB);
    atomic_store(&slow_error, ERROR_NO_ANSWER);
    check_refused("/dev/slow/1", "/dev/slow/1, which it needs: not answering");
    atomic_store(&slow_error, OK);
    check_refused("/dev/slow/1", "/dev/slow/1, which it needs: is damaged");

    /* It is there, but without the function. */
    int number, missing = logged_times("cannot load one: none of its libraries has seven\n");
    put_one("base.1");
    CHECK(start_path(ONE, &number) == ERROR_NO_LIBRARY);
    CHECK(logged_times("cannot load one: none of its libraries has seven\n") == missing + 1);

    /* One that another library needs. */
    put_library("/sd/lib/lk01.1", "chain.1", "base.1", "no.1");
    check_refused("lk01.1", "no library no.1, which lk01.1 needs");
    remove_library("lk01.1");
    for (const char *const *name = (const char *const[]){ "cut.1", "empty.1", "other.1", "program.1", NULL };
         *name; name++)
        remove_library(*name);
}

static void chain_name(char name[8], int i)
{
    snprintf(name, 8, "lk%02d.1", i % 100);
}

/* lk01.1 needs lk02.1, and so on, and all need base.1. The last one needs `end`. */
static void put_chain(int count, const char *end)
{
    char name[8], next[8], path[32];

    for (int i = 1; i <= count; i++) {
        chain_name(name, i);
        chain_name(next, i + 1);
        snprintf(path, sizeof path, "/sd/lib/%s", name);
        put_library(path, "chain.1", "user-test.1", i < count ? next : end);
    }
}

static void remove_chain(int count)
{
    char name[8];

    for (int i = 1; i <= count; i++) {
        chain_name(name, i);
        remove_library(name);
    }
}

static void test_long(void)
{
    put_chain(MOST - 2, "user-test.1");
    check_one("lk01.1");
    put_chain(MOST - 1, "user-test.1");
    check_refused("lk01.1", "base.1, which lk15.1 needs: more than 16 libraries");
    remove_chain(MOST - 1);

    put_chain(2, "lk01.1");
    check_refused("lk01.1", "lk01.1 and lk02.1 need each other");
    put_chain(1, "lk01.1");
    check_refused("lk01.1", "lk01.1 and lk01.1 need each other");
    remove_chain(2);
}

/* Only in the emulator: the board has the real image of /rom. */
static void test_rom(void)
{
#ifndef ESP_PLATFORM
    put("/sd/lib/both.1", "x", 1);
    check_one("both.1");
    put_library("/sd/lib/torn.1", "user-test.1", NULL, NULL);
    check_refused("torn.1", "torn.1, which it needs: is damaged");
    remove_library("both.1");
    remove_library("torn.1");
#endif
}

static void test_stopped(void)
{
    Started s;

    put_one("/dev/slow/1");
    atomic_store(&slow_size, 1024 * KB);
    atomic_store(&slow_waits, true);
    atomic_store(&slow_reads, 0);
    start_program(&s, "s", ONE, "");
    WAIT_SOON(atomic_load(&slow_reads) == 1);
    CHECK(process_end(s.number) == OK);
    atomic_store(&slow_waits, false);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED && atomic_load(&slow_reads) == 1);
    wait_programs(0);
}

static void test_no_memory(size_t free)
{
    int number;

    atomic_store(&slow_reads, 0);
    atomic_store(&slow_size, free - MEMORY_KEPT_FREE / 2);
    CHECK(start_path(ONE, &number) == ERROR_NO_MEMORY && atomic_load(&slow_reads) == 0);
}

static void put_all(void)
{
    static const char *const libraries[] = { "base.1", "links.1", "again.1", "user-test.1" };
    static const char *const programs[] = { "sleep-forever", "replace" };
    Database *card = open_db("/sd", OPEN_WRITE);
    char path[40];
    size_t size;

    CHECK(db_set_empty(card, "lib", DB_OBJECT) == OK && db_set_text(card, "lib/type", "folder") == OK);
    CHECK(db_close(card) == OK);
    for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
        snprintf(path, sizeof path, "/sd/lib/%s", libraries[i]);
        put_library(path, libraries[i], NULL, NULL);
    }
    for (size_t i = 0; i < sizeof programs / sizeof programs[0]; i++) {
        void *file = program_file(programs[i], &size);

        snprintf(path, sizeof path, "/tmp/%s.prog", programs[i]);
        put(path, file, size);
        mem_free(file);
    }
    put(LINKS, program, program_size);
}

void kernel_main(void)
{
    make_card(&cards[0], 4000, 1); /* 2 MB */
    program_tests_init("use-links");
    CHECK(resolver_add("slow", open_slow, NULL));
    drivers_start(drivers);
    fs_start();
    put_in(&cards[0]);
    WAIT_SOON(fs_next(NULL));
    put_all();

    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        test_started();
        test_info();
        test_replaced();
        test_paths();
        test_wrong();
        test_long();
        test_rom();
        test_stopped();
        test_no_memory(before);
        if (i > 0)
            check_memory(before);
    }
    drivers_stop();
    test_end();
}

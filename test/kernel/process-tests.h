/* Help for the tests of what is in /proc. */
#ifndef PROCESS_TESTS_H
#define PROCESS_TESTS_H

#include "database-values.h"
#include "process.h"

#define KB 1024

static inline void wait_programs(size_t count)
{
    WAIT_SOON(processes_list(NULL, 0) == count);
    CHECK(processes_list(NULL, 0) == count);
}

static inline Error open_error(const char *path, unsigned how)
{
    OpenResource *open;
    Error e = resolver_open(path, how, &open);

    if (e == OK)
        resolver_close(open);
    return e;
}

/* The names inside a key of a folder or database, with a space after each. */
static inline const char *names_inside(Database *db, const char *inside)
{
    static char all[512];
    char name[64], text[64];
    Keys *keys;
    DbValue value = { .text = text, .text_size = sizeof text };

    all[0] = '\0';
    CHECK(db_keys_start(db, inside, &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK) {
        strncat(all, name, sizeof all - strlen(all) - 1);
        strncat(all, " ", sizeof all - strlen(all) - 1);
        value.text_size = sizeof text;
    }
    db_keys_end(keys);
    return all;
}

static inline const char *names_in(const char *path)
{
    Database *db = open_db(path, OPEN_READ);
    const char *all = names_inside(db, "");

    CHECK(db_close(db) == OK);
    return all;
}

/* What the module itself answers, without what the calls of databases check. */
static inline Error update(const char *path, const DbChange *changes)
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

static inline void do_nothing(void *arg)
{
    (void)arg;
}

/* On the board, the memory of the threads that ended comes back only when another is created. */
static inline size_t free_memory(void)
{
    CHECK(thread_create("nothing", do_nothing, NULL, 4 * KB, PRIORITY_NORMAL));
    thread_sleep(2);
    return mem_free_size();
}

/* Once no thread is ending any more, so that it stays the same. */
static inline size_t settled_memory(void)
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

/* The board's allocator leaves with a block what is too small to split off it, up to 12 bytes, so the free
 * memory may end a little lower without a leak: the smallest block of all takes 16. */
#ifdef ESP_PLATFORM
#define NOT_A_LEAK 12
#else
#define NOT_A_LEAK 0
#endif

static inline void check_memory(size_t before)
{
    size_t free;

    WAIT_SOON((free = free_memory()) + NOT_A_LEAK >= before);
    CHECK(free + NOT_A_LEAK >= before);
}

#endif

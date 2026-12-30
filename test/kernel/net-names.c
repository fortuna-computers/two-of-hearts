/* /net/names: the addresses of names, and the names of addresses, with a network of the test's own. */
#include "network-driver.h"
#include "process-tests.h"

#include "driver.h"
#include "module.h"
#include "net/internal.h"
#include "resolver.h"

#define SOON_MS (SOON_US / 1000)
#define STACK 8192
#define MANY 6 /* more than the driver takes at once */

/* ---- The time that net sees: it passes only when the test says ---- */

static _Atomic uint64_t now_us = 1000000;

static uint64_t give_time(void)
{
    return atomic_load(&now_us);
}

static void pass_seconds(unsigned seconds)
{
    atomic_fetch_add(&now_us, seconds * UINT64_C(1000000));
    net_wake();
}

/* ---- Short forms ---- */

static Error open_result(const char *path, uint32_t limit_ms)
{
    Database *db;
    Error e = db_open(path, OPEN_READ, &db, NULL, limit_ms);

    if (e == OK)
        CHECK(db_close(db) == OK);
    return e;
}

/* The texts at `key`, or in the list there, with a space after each. */
static const char *found(const char *path, const char *key)
{
    static char all[200];
    char text[64];
    Database *db;
    Error e = db_open(path, OPEN_READ, &db, NULL, SOON_MS);

    CHECK(e == OK);
    if (e != OK)
        return error_text(e);
    all[0] = '\0';
    if (db_get_text(db, key, text, sizeof text, NULL) == OK)
        snprintf(all, sizeof all, "%s ", text);
    for (int i = 0; i < 10; i++) {
        char item[40];

        snprintf(item, sizeof item, "%s/%d", key, i);
        if (db_get_text(db, item, text, sizeof text, NULL) != OK)
            break;
        size_t used = strlen(all);
        snprintf(all + used, sizeof all - used, "%s ", text);
    }
    CHECK(db_close(db) == OK);
    return all;
}

static bool only_key(const char *path, const char *key)
{
    char name[20], text[40];
    DbValue value = { .text = text, .text_size = sizeof text };
    Database *db;
    Keys *keys;

    CHECK(db_open(path, OPEN_READ, &db, NULL, SOON_MS) == OK);
    CHECK(db_keys_start(db, "", &keys) == OK);
    bool only = db_keys_next(keys, name, sizeof name, &value) == OK && strcmp(name, key) == 0 &&
                db_keys_next(keys, name, sizeof name, &value) == ERROR_KEYS_END;
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
    return only;
}

#define FOUND(path, key, expected) CHECK(strcmp(found("/net/names/" path, key), expected) == 0)
#define FAILS(path, error) CHECK(open_result("/net/names/" path, SOON_MS) == (error))

/* ---- The tests ---- */

static void test_this_computer(void)
{
    FOUND("localhost", "addresses", "127.0.0.1 ");
    FOUND("LOCALHOST", "addresses", "127.0.0.1 ");
    FOUND("127.0.0.1", "name", "localhost ");
    FOUND("::1", "name", "localhost ");
}

static void test_paths(void)
{
    CHECK(strcmp(names_in("/net/names"), "") == 0);
    FAILS("one:80", ERROR_FILE_BAD_NAME);
    FAILS("a b", ERROR_FILE_BAD_NAME);
    FAILS("one/addresses", ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/namesx", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/names/one", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
}

static void test_found(void)
{
    FOUND("one", "addresses", "10.0.0.1 ");
    FOUND("two", "addresses", "10.0.0.2 10.0.0.1 ");
    FOUND("mixed", "addresses", "10.0.0.2 10.0.0.3 fd00::1 "); /* IPv4 first */
    CHECK(only_key("/net/names/one", "addresses"));
    FAILS("none", ERROR_NETWORK_NOT_FOUND);
    FAILS("missing", ERROR_NETWORK_NOT_FOUND);

    FOUND("10.0.0.1", "name", "one.example.com ");
    CHECK(only_key("/net/names/10.0.0.1", "name"));
    FAILS("10.0.0.2", ERROR_NETWORK_NOT_FOUND);
    FAILS("10.0.0.3", ERROR_NETWORK_NOT_FOUND); /* what it is called is no name */
}

static void test_read_only(void)
{
    Database *db = NULL;
    Error e = db_open("/net/names/one", OPEN_WRITE, &db, NULL, SOON_MS);

    if (e == OK) {
        CHECK(db_set_text(db, "addresses/0", "10.0.0.9") != OK);
        db_close(db);
    }
    FOUND("one", "addresses", "10.0.0.1 ");
}

static void test_offline(void)
{
    set_online(false);
    FAILS("one", ERROR_NETWORK_NONE);
    FAILS("10.0.0.1", ERROR_NETWORK_NONE);
    test_this_computer();
    set_online(true);
}

/* A driver that can't find the name of an address. */
static void test_not_supported(void)
{
    fake_driver.find_name = NULL;
    FAILS("10.0.0.1", ERROR_NOT_SUPPORTED);
    FOUND("127.0.0.1", "name", "localhost ");
    FOUND("one", "addresses", "10.0.0.1 ");
    fake_driver.find_name = find_name_fake;
}

/* ---- Opens in threads of their own ---- */

typedef struct {
    const char *path;
    uint32_t limit_ms;
    Error error;
    atomic_bool over;
} Call;

static void run_call(void *arg)
{
    Call *c = arg;

    c->error = open_result(c->path, c->limit_ms);
    atomic_store(&c->over, true);
}

static void start(Call *c, const char *path, uint32_t limit_ms)
{
    *c = (Call){ .path = path, .limit_ms = limit_ms };
    CHECK(thread_create("call", run_call, c, STACK, PRIORITY_NORMAL));
}

static Error finish(Call *c)
{
    WAIT_SOON(atomic_load(&c->over));
    CHECK(atomic_load(&c->over));
    if (!atomic_load(&c->over))
        test_end();
    return c->error;
}

static void test_many(void)
{
    Call calls[MANY];
    int asked = atomic_load(&searches_asked);

    answer_held(false);
    for (int i = 0; i < MANY; i++)
        start(&calls[i], "/net/names/held", FOREVER);
    WAIT_SOON(atomic_load(&searches_asked) - asked == SEARCHES);
    thread_sleep(20);
    CHECK(atomic_load(&searches_asked) - asked == SEARCHES);
    answer_held(true);
    for (int i = 0; i < MANY; i++)
        CHECK(finish(&calls[i]) == OK);
    CHECK(atomic_load(&searches_asked) - asked == MANY); /* each asks again */
}

static void test_given_up(void)
{
    Call calls[2];
    int cancelled = atomic_load(&cancels), asked = atomic_load(&searches_asked);

    CHECK(open_result("/net/names/silent", 30) == ERROR_TIME_LIMIT);
    CHECK(atomic_load(&cancels) == cancelled + 1);

    /* The 30 s of net itself, when the program has no limit. The second one begins later, and ends later. */
    start(&calls[0], "/net/names/silent", FOREVER);
    WAIT_SOON(atomic_load(&searches_asked) == asked + 2);
    pass_seconds(10);
    start(&calls[1], "/net/names/10.0.0.77", FOREVER);
    WAIT_SOON(atomic_load(&searches_asked) == asked + 3);
    pass_seconds(19);
    thread_sleep(20);
    CHECK(!atomic_load(&calls[0].over) && !atomic_load(&calls[1].over));
    pass_seconds(1);
    CHECK(finish(&calls[0]) == ERROR_TIME_LIMIT);
    thread_sleep(20);
    CHECK(!atomic_load(&calls[1].over));
    pass_seconds(10);
    CHECK(finish(&calls[1]) == ERROR_TIME_LIMIT);
    CHECK(atomic_load(&cancels) == cancelled + 3);
    FOUND("one", "addresses", "10.0.0.1 ");
}

static void test_restart(void)
{
    Call call;
    int asked = atomic_load(&searches_asked);

    start(&call, "/net/names/silent", FOREVER);
    WAIT_SOON(atomic_load(&searches_asked) == asked + 1);
    CHECK(driver_restart(&fake_driver.common) == OK);
    CHECK(finish(&call) == ERROR_NETWORK_CONNECTION_LOST);
    FOUND("one", "addresses", "10.0.0.1 ");
}

static void test_all(void)
{
    test_this_computer();
    test_found();
    test_read_only();
    test_offline();
    test_not_supported();
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    resolver_init();
    modules_init();
    net_set_time(give_time);
    FAILS("one", ERROR_NETWORK_NONE);
    test_this_computer(); /* also without a driver */
    drivers_start(fake_drivers);
    test_paths();
    test_all();
    set_events_first(true);
    test_all();
    set_events_first(false);
    test_many();
    test_given_up();
    test_restart();

    size_t before = settled_memory();
    test_all();
    test_many();
    test_given_up();
    CHECK(settled_memory() == before);
    test_end();
}

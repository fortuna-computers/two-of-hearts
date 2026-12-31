/* What the tests of /net/wifi share: the time, which only the test moves, and short forms for `known`. After
 * settings-tests.h. */
#ifndef WIFI_TESTS_H
#define WIFI_TESTS_H

#include "net/internal.h"
#include "net/wifi.h"
#include "wifi-driver.h"

#define KNOWN "/net/wifi/known"
#define SOON_MS (SOON_US / 1000)

static Database *known; /* the test opens it */

static Lock time_lock;
static uint64_t test_us = 1000000;

static inline uint64_t give_time(void)
{
    lock(&time_lock);
    uint64_t now = test_us;
    unlock(&time_lock);
    return now;
}

static inline void pass_ms(uint32_t ms)
{
    lock(&time_lock);
    test_us += ms * UINT64_C(1000);
    unlock(&time_lock);
    net_wifi_wake();
}

/* Adds a network, or gives it another password. NULL: none. */
static inline Error add(const char *name, const char *password)
{
    char key[80];
    Error e = type_error(known, name) == OK ? OK : db_set_empty(known, name, DB_OBJECT);

    snprintf(key, sizeof key, "%s/password", name);
    if (e == OK && password)
        e = db_set_text(known, key, password);
    if (e == OK)
        e = db_flush(known);
    if (e != OK)
        db_undo(known);
    return e;
}

static inline Error forget(const char *name)
{
    Error e = db_remove(known, name);

    if (e == OK)
        e = db_flush(known);
    if (e != OK)
        db_undo(known);
    return e;
}

static inline Error set_bool(Database *db, const char *key, bool value)
{
    Error e = db_set_bool(db, key, value);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static inline Error set_text(Database *db, const char *key, const char *value)
{
    Error e = db_set_text(db, key, value);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static inline bool state_is(const char *name, const char *expected)
{
    char key[80];

    snprintf(key, sizeof key, "%s/state", name);
    return text_is(known, key, expected);
}

#define STATE(name, expected)                  \
    do {                                       \
        WAIT_SOON(state_is(name, expected));   \
        CHECK(state_is(name, expected));       \
    } while (0)

/* What the thread is doing, as in the part. */
static inline bool thread_is(WifiState expected)
{
    lock(&net_lock);
    bool same = wifi_state == expected;
    unlock(&net_lock);
    return same;
}

#define THREAD(expected)                \
    do {                                \
        WAIT_SOON(thread_is(expected)); \
        CHECK(thread_is(expected));     \
    } while (0)

/* Joins a new one, whatever is connected. */
static inline void join_new(const char *name, const char *password, const char *expected_calls)
{
    CHECK(add(name, password) == OK);
    CALLED(expected_calls);
    STATE(name, "joining");
    answer(OK);
    STATE(name, "connected");
}

#endif

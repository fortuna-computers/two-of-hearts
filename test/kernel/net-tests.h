/* Short forms for the tests of connections and servers, with the network of network-driver.h. */
#ifndef NET_TESTS_H
#define NET_TESTS_H

#include "network-driver.h"
#include "process-tests.h"

#include "part.h"
#include "resolver.h"
#include "resolver/waits.h"
#include "stream.h"

#define SOON_MS (SOON_US / 1000)
#define STACK 8192

/* ---- Short forms ---- */

static inline Stream *open_now(const char *path)
{
    Stream *s;
    Error e = stream_open(path, OPEN_WRITE, &s, SOON_MS);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return s;
}

static inline Error open_fails(const char *path, uint32_t limit_ms)
{
    Stream *s;
    Error e = stream_open(path, OPEN_WRITE, &s, limit_ms);

    CHECK(e != OK && !s);
    if (e == OK)
        stream_close(s);
    return e;
}

/* A text or number of the settings at this path; "none" if it isn't there. */
static inline const char *setting(const char *path, const char *key)
{
    static char text[64];
    int64_t number;
    bool boolean;
    Database *db = open_db(path, OPEN_READ);
    Error e = db_get_text(db, key, text, sizeof text, NULL);

    if (e == ERROR_WRONG_TYPE && db_get_int(db, key, &number) == OK)
        snprintf(text, sizeof text, "%d", (int)number);
    else if (e == ERROR_WRONG_TYPE && db_get_bool(db, key, &boolean) == OK)
        strcpy(text, boolean ? "true" : "false");
    else if (e != OK)
        strcpy(text, e == ERROR_NOT_FOUND ? "none" : "?");
    CHECK(db_close(db) == OK);
    return text;
}

#define FIRST "/net/tcp/connections/1"
#define SETTING_OF(name, key, expected) \
    CHECK(strcmp(setting("/net/tcp/connections/" name "/settings", key), expected) == 0)
#define SETTING(key, expected) SETTING_OF("1", key, expected)

static inline uint64_t part_value(const char *name)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("net"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.unsigned_number;
}

/* Nothing is left of any connection, here or in the driver. */
static inline void check_nothing_left(void)
{
    CHECK(strcmp(names_in("/net/tcp/connections"), "") == 0);
    CHECK(strcmp(names_in("/net/udp/connections"), "") == 0);
    CHECK(part_value("connections_open") == 0 && part_value("searches") == 0);
    CHECK(atomic_load(&fakes_open) == 0);
}

static inline bool is_ready(Stream *s, WaitFor wanted, uint32_t limit_ms)
{
    StreamWait wait = { .stream = s, .wanted = wanted };
    Error e = stream_wait(&wait, 1, limit_ms);

    CHECK(e == OK || e == ERROR_TIME_LIMIT);
    return e == OK && wait.ready;
}

static inline bool reads(Stream *s, const char *expected)
{
    char text[200];
    size_t got;

    return stream_read(s, text, sizeof text, &got, SOON_MS) == OK && got == strlen(expected) &&
           memcmp(text, expected, got) == 0;
}

/* ---- A call that waits, in a thread of its own ---- */

/* The resolver asks before each sleep, which tells that a thread is about to wait. */
static atomic_int sleeps;

static inline bool count_sleep(void)
{
    atomic_fetch_add(&sleeps, 1);
    return false;
}

typedef enum { DO_OPEN, DO_READ, DO_WRITE } CallKind;
typedef struct {
    CallKind kind;
    const char *path;
    uint32_t limit_ms; /* OPEN; 0: none */
    Stream *stream;    /* OPEN: what it gave */
    Error error;
    atomic_bool over;
} Call;

static inline void run_call(void *arg)
{
    static const char data[500];
    char byte;
    Call *c = arg;

    c->error = c->kind == DO_OPEN   ? stream_open(c->path, OPEN_WRITE, &c->stream,
                                                       c->limit_ms ? c->limit_ms : FOREVER)
               : c->kind == DO_READ ? stream_read(c->stream, &byte, 1, NULL, FOREVER)
                                    : stream_write(c->stream, data, sizeof data, NULL, FOREVER);
    atomic_store(&c->over, true);
}

static inline void start(Call *c)
{
    atomic_store(&c->over, false);
    CHECK(thread_create("call", run_call, c, STACK, PRIORITY_NORMAL));
}

static inline void start_waiting(Call *c)
{
    int before = atomic_load(&sleeps);

    start(c);
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&c->over));
}

static inline Error finish(Call *c)
{
    WAIT_SOON(atomic_load(&c->over));
    CHECK(atomic_load(&c->over));
    if (!atomic_load(&c->over))
        test_end();
    return c->error;
}

#endif

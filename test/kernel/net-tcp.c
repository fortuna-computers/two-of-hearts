/* /net/tcp: connections by their short path, and what /net/tcp/connections shows of them, with a network of the
 * test's own. */
#include "network-driver.h"
#include "process-tests.h"

#include "driver.h"
#include "module.h"
#include "part.h"
#include "resolver.h"
#include "resolver/waits.h"
#include "stream.h"

#define SOON_MS (SOON_US / 1000)
#define STACK 8192
#define ONE "/net/tcp/10.0.0.1:80" /* it opens */
#define FIRST "/net/tcp/connections/1"
#define MOST 32
#define THREADS 4
#define ROUNDS 1000 /* of all of them */

/* ---- Short forms ---- */

static Stream *open_now(const char *path)
{
    Stream *s;
    Error e = stream_open(path, OPEN_WRITE, &s, SOON_MS);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return s;
}

static Error open_fails(const char *path, uint32_t limit_ms)
{
    Stream *s;
    Error e = stream_open(path, OPEN_WRITE, &s, limit_ms);

    CHECK(e != OK && !s);
    if (e == OK)
        stream_close(s);
    return e;
}

/* A text or number of the settings of connection 1; "none" if it isn't there. */
static const char *setting(const char *key)
{
    static char text[64];
    int64_t number;
    bool boolean;
    Database *db = open_db(FIRST "/settings", OPEN_READ);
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

#define SETTING(key, expected) CHECK(strcmp(setting(key), expected) == 0)

static uint64_t part_value(const char *name)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("net"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.unsigned_number;
}

/* Nothing is left of any connection, here or in the driver. */
static void check_nothing_left(void)
{
    CHECK(strcmp(names_in("/net/tcp/connections"), "") == 0);
    CHECK(part_value("connections_open") == 0 && part_value("searches") == 0);
    CHECK(atomic_load(&fakes_open) == 0);
}

static bool is_ready(Stream *s, WaitFor wanted, uint32_t limit_ms)
{
    StreamWait wait = { .stream = s, .wanted = wanted };
    Error e = stream_wait(&wait, 1, limit_ms);

    CHECK(e == OK || e == ERROR_TIME_LIMIT);
    return e == OK && wait.ready;
}

static bool reads(Stream *s, const char *expected)
{
    char text[200];
    size_t got;

    return stream_read(s, text, sizeof text, &got, SOON_MS) == OK && got == strlen(expected) &&
           memcmp(text, expected, got) == 0;
}

/* ---- A call that waits, in a thread of its own ---- */

/* The resolver asks before each sleep, which tells that a thread is about to wait. */
static atomic_int sleeps;

static bool count_sleep(void)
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

static void run_call(void *arg)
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

static void start(Call *c)
{
    atomic_store(&c->over, false);
    CHECK(thread_create("call", run_call, c, STACK, PRIORITY_NORMAL));
}

static void start_waiting(Call *c)
{
    int before = atomic_load(&sleeps);

    start(c);
    WAIT_SOON(atomic_load(&sleeps) > before);
    CHECK(atomic_load(&sleeps) > before && !atomic_load(&c->over));
}

static Error finish(Call *c)
{
    WAIT_SOON(atomic_load(&c->over));
    CHECK(atomic_load(&c->over));
    if (!atomic_load(&c->over))
        test_end();
    return c->error;
}

/* ---- The tests ---- */

static void test_no_driver(void)
{
    CHECK(open_fails(ONE, SOON_MS) == ERROR_NETWORK_NONE);
    CHECK(open_fails("/net/tcp/localhost:80", SOON_MS) == ERROR_NETWORK_NONE);
    CHECK(open_fails("/net/tcp/one:80", SOON_MS) == ERROR_NETWORK_NONE);
}

static void test_paths(void)
{
    CHECK(strcmp(names_in("/net"), "tcp ") == 0);
    CHECK(strcmp(names_in("/net/tcp"), "connections ") == 0);
    CHECK(strcmp(names_in("/net/tcp/connections"), "") == 0);
    CHECK(open_error("/net/x", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/tcpx", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/tcp/10.0.0.1:80/x", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/tcp/connections/1", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/tcp/connections/1/data", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/tcp/one", OPEN_READ) == ERROR_FILE_BAD_NAME);
    CHECK(open_error("/net/tcp/one:0", OPEN_READ) == ERROR_FILE_BAD_NAME);
    CHECK(open_error("/net/tcp/:80", OPEN_READ) == ERROR_FILE_BAD_NAME);
    CHECK(open_error(ONE, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);

    Stream *s = open_now(ONE);
    CHECK(strcmp(names_in("/net/tcp/connections"), "1 ") == 0);
    CHECK(strcmp(names_in(FIRST), "data settings ") == 0);
    CHECK(strcmp(names_in(FIRST "/settings"),
                 "state from to address program keepalive no_delay sending ") == 0);
    Database *db = open_db("/net/tcp/connections", OPEN_READ);
    char text[20];
    CHECK(db_get_text(db, "1/type", text, sizeof text, NULL) == OK && strcmp(text, "folder") == 0);
    CHECK(db_close(db) == OK);
    db = open_db(FIRST, OPEN_READ);
    CHECK(db_get_text(db, "data/type", text, sizeof text, NULL) == OK && strcmp(text, "stream") == 0);
    CHECK(db_get_text(db, "settings/type", text, sizeof text, NULL) == OK &&
          strcmp(text, "database") == 0);
    CHECK(db_get_text(db, "settings/date", text, sizeof text, NULL) == ERROR_NOT_FOUND);
    CHECK(db_get_text(db, "other/type", text, sizeof text, NULL) == ERROR_NOT_FOUND);
    CHECK(db_close(db) == OK);
    CHECK(open_error(FIRST "/data", OPEN_READ) == ERROR_IN_USE);
    CHECK(open_error(FIRST "/other", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(FIRST "/data/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(open_error("/net/tcp/connections/12", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(stream_close(s) == OK);

    CHECK(db_open(ONE, OPEN_READ, &db, NULL, SOON_MS) == ERROR_WRONG_TYPE);
    check_nothing_left();
}

static void test_simple(void)
{
    Stream *s = open_now(ONE), *other;

    SETTING("state", "open");
    SETTING("error", "none");
    SETTING("from", "10.0.0.100:5000");
    SETTING("to", "10.0.0.1:80");
    SETTING("address", "10.0.0.1:80");
    SETTING("program", "0");
    SETTING("keepalive", "false");
    SETTING("no_delay", "false");
    SETTING("sending", "true");
    SETTING("other", "none");
    CHECK(stream_write(s, "hello", 5, NULL, 0) == OK && reads(s, "hello"));
    CHECK(stream_write(s, "", 0, NULL, 0) == OK);

    /* Each open is another one, with the lowest free number. */
    other = open_now(ONE);
    CHECK(strcmp(names_in("/net/tcp/connections"), "1 2 ") == 0);
    CHECK(part_value("connections_open") == 2);
    CHECK(stream_write(other, "other", 5, NULL, 0) == OK);
    CHECK(!is_ready(s, WAIT_READ, 0) && reads(other, "other"));
    CHECK(stream_close(s) == OK);
    CHECK(strcmp(names_in("/net/tcp/connections"), "2 ") == 0);
    s = open_now(ONE);
    CHECK(strcmp(names_in("/net/tcp/connections"), "2 1 ") == 0);
    CHECK(stream_close(s) == OK && stream_close(other) == OK);
    check_nothing_left();
}

static void check_reached(const char *path, const char *to, const char *address)
{
    Stream *s = open_now(path);

    SETTING("to", to);
    SETTING("address", address);
    CHECK(stream_write(s, "x", 1, NULL, 0) == OK && reads(s, "x"));
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

static void test_addresses(void)
{
    check_reached("/net/tcp/one:80", "one:80", "10.0.0.1:80");
    check_reached("/net/tcp/two:80", "two:80", "10.0.0.1:80");
    /* IPv4 first: the first refuses, the second can't, and the IPv6 one is the last. */
    check_reached("/net/tcp/mixed:8080", "mixed:8080", "[fd00::1]:8080");
    check_reached("/net/tcp/[fd00:0::1]:80", "[fd00:0::1]:80", "[fd00::1]:80");
    CHECK(open_fails("/net/tcp/bad:80", SOON_MS) == ERROR_NETWORK_REFUSED); /* of the last */
    CHECK(open_fails("/net/tcp/none:80", SOON_MS) == ERROR_NETWORK_NOT_FOUND);
    CHECK(open_fails("/net/tcp/missing:80", SOON_MS) == ERROR_NETWORK_NOT_FOUND);
    CHECK(open_fails("/net/tcp/10.0.0.2:80", SOON_MS) == ERROR_NETWORK_REFUSED);
    CHECK(open_fails("/net/tcp/10.0.0.3:80", SOON_MS) == ERROR_NETWORK_UNREACHABLE);
    check_nothing_left();
}

static void test_offline(void)
{
    set_online(false);
    CHECK(open_fails(ONE, SOON_MS) == ERROR_NETWORK_NONE);
    CHECK(open_fails("/net/tcp/one:80", SOON_MS) == ERROR_NETWORK_NONE);
    check_reached("/net/tcp/localhost:80", "localhost:80", "127.0.0.1:80");
    check_reached("/net/tcp/[::1]:80", "[::1]:80", "[::1]:80");
    set_online(true);
}

static void test_most(void)
{
    Stream *streams[MOST];

    for (int i = 0; i < MOST; i++)
        streams[i] = open_now(ONE);
    CHECK(part_value("connections_open") == MOST);
    CHECK(open_fails(ONE, SOON_MS) == ERROR_NO_MEMORY);
    CHECK(open_fails("/net/tcp/one:80", SOON_MS) == ERROR_NO_MEMORY);
    CHECK(stream_close(streams[7]) == OK);
    streams[7] = open_now("/net/tcp/one:80");
    for (int i = 0; i < MOST; i++)
        CHECK(stream_close(streams[i]) == OK);
    check_nothing_left();
}

static void test_many_searches(void)
{
    Call calls[6];
    int asked = atomic_load(&searches_asked);

    answer_held(false);
    for (int i = 0; i < 6; i++) {
        calls[i] = (Call){ .kind = DO_OPEN, .path = "/net/tcp/held:80" };
        start_waiting(&calls[i]);
    }
    WAIT_SOON(atomic_load(&searches_asked) - asked == SEARCHES);
    thread_sleep(20);
    CHECK(atomic_load(&searches_asked) - asked == SEARCHES && part_value("searches") == 6);
    answer_held(true);
    for (int i = 0; i < 6; i++)
        CHECK(finish(&calls[i]) == OK);
    CHECK(atomic_load(&searches_asked) - asked == 6);
    for (int i = 0; i < 6; i++)
        CHECK(stream_close(calls[i].stream) == OK);

    /* One that is given up leaves its place to the next. */
    int cancelled = atomic_load(&cancels);
    answer_held(false);
    for (int i = 0; i < SEARCHES; i++) {
        calls[i] = (Call){ .kind = DO_OPEN, .path = "/net/tcp/held:80", .limit_ms = i == 0 ? 100 : 0 };
        start_waiting(&calls[i]);
    }
    CHECK(stream_close(open_now("/net/tcp/one:80")) == OK);
    CHECK(finish(&calls[0]) == ERROR_TIME_LIMIT && atomic_load(&cancels) == cancelled + 1);
    answer_held(true);
    for (int i = 1; i < SEARCHES; i++)
        CHECK(finish(&calls[i]) == OK && stream_close(calls[i].stream) == OK);
    check_nothing_left();
}

static void test_closed(void)
{
    /* While its name is searched, while it connects, and after it failed. */
    CHECK(open_fails("/net/tcp/silent:80", 0) == ERROR_TIME_LIMIT);
    CHECK(open_fails("/net/tcp/silent:80", 30) == ERROR_TIME_LIMIT);
    check_nothing_left();
    CHECK(open_fails("/net/tcp/10.0.0.4:80", 0) == ERROR_TIME_LIMIT);
    CHECK(open_fails("/net/tcp/10.0.0.4:80", 30) == ERROR_TIME_LIMIT);
    CHECK(open_fails("/net/tcp/slow:80", 30) == ERROR_TIME_LIMIT);
    check_nothing_left();

    Stream *s = open_now(ONE);
    Call read = { .kind = DO_READ, .stream = s };
    CHECK(stream_write(s, "lost", 4, NULL, 0) == OK);
    CHECK(is_ready(s, WAIT_READ, 0));
    CHECK(reads(s, "lost"));
    start_waiting(&read);
    CHECK(stream_write(s, "x", 1, NULL, 0) == OK && finish(&read) == OK);
    start_waiting(&read);
    break_last();
    CHECK(finish(&read) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(is_ready(s, WAIT_READ, 0) && is_ready(s, WAIT_WRITE, 0));
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_NETWORK_CONNECTION_LOST);
    SETTING("state", "failed");
    SETTING("error", "connection lost");
    SETTING("from", "10.0.0.100:5000");
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

/* What opens or reads gets the error, and nothing of before is used in the new driver. */
static void test_restarts(void)
{
    static const char *const paths[] = { "/net/tcp/silent:80", "/net/tcp/10.0.0.4:80" };
    Call call = { .kind = DO_OPEN };

    for (int i = 0; i < 2; i++) {
        call.path = paths[i];
        start_waiting(&call);
        if (i == 1)
            WAIT_SOON(atomic_load(&fakes_open) == 1);
        CHECK(driver_restart(&fake_driver.common) == OK);
        CHECK(finish(&call) == ERROR_NETWORK_CONNECTION_LOST);
        check_nothing_left();
    }

    Stream *s = open_now(ONE);
    call = (Call){ .kind = DO_READ, .stream = s };
    start_waiting(&call);
    CHECK(driver_restart(&fake_driver.common) == OK);
    CHECK(finish(&call) == ERROR_NETWORK_CONNECTION_LOST);
    Stream *other = open_now(ONE);
    CHECK(strcmp(names_in("/net/tcp/connections"), "1 2 ") == 0);
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(stream_close(s) == OK && atomic_load(&fakes_open) == 1);
    CHECK(stream_write(other, "x", 1, NULL, 0) == OK && reads(other, "x"));
    CHECK(stream_close(other) == OK);
    check_nothing_left();
}

static void test_waits(void)
{
    Stream *s = open_now(ONE);
    char text[4];
    size_t got;

    CHECK(!is_ready(s, WAIT_READ, 0) && is_ready(s, WAIT_WRITE, 0));
    arrive("12345", false);
    CHECK(is_ready(s, WAIT_READ, SOON_MS) && is_ready(s, WAIT_READ, 0));
    CHECK(reads(s, "12345"));
    CHECK(!is_ready(s, WAIT_READ, 0) && !is_ready(s, WAIT_READ, 20));
    arrive("abcdef", false);
    CHECK(is_ready(s, WAIT_READ, SOON_MS));
    CHECK(stream_read(s, text, 1, &got, 0) == OK && got == 1 && text[0] == 'a');
    CHECK(is_ready(s, WAIT_READ, 0));
    CHECK(stream_read(s, text, 4, &got, 0) == OK && got == 4 && memcmp(text, "bcde", 4) == 0);
    CHECK(is_ready(s, WAIT_READ, 0) && reads(s, "f"));

    /* The end comes after what was sent before it, and then each time. */
    arrive("last", true);
    CHECK(is_ready(s, WAIT_READ, 0) && reads(s, "last"));
    for (int i = 0; i < 2; i++) {
        CHECK(is_ready(s, WAIT_READ, 0));
        CHECK(stream_read(s, text, 4, &got, SOON_MS) == ERROR_STREAM_END && got == 0);
    }
    CHECK(stream_write(s, "x", 1, NULL, 0) == OK);
    SETTING("state", "open");
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

static void test_full(void)
{
    static const char data[100];
    char text[ROOM];
    size_t written, got, total = 0;
    Stream *s = open_now(ONE);
    Call write = { .kind = DO_WRITE, .stream = s };

    CHECK(stream_write(s, data, sizeof data, &written, 0) == ERROR_TIME_LIMIT && written == ROOM);
    CHECK(!is_ready(s, WAIT_WRITE, 0) && !is_ready(s, WAIT_WRITE, 20));
    CHECK(stream_read(s, text, 10, &got, 0) == OK && got == 10);
    CHECK(is_ready(s, WAIT_WRITE, 0));
    CHECK(stream_read(s, text, sizeof text, &got, 0) == OK && got == ROOM - 10);

    start(&write);
    while (total < 500 && stream_read(s, text, sizeof text, &got, SOON_MS) == OK)
        total += got;
    CHECK(total == 500 && finish(&write) == OK);

    start_waiting(&write); /* a writer whose connection breaks */
    break_last();
    CHECK(finish(&write) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

static void test_left_settings(void)
{
    Stream *s = open_now(ONE);
    Database *settings = open_db(FIRST "/settings", OPEN_READ), *folder = open_db(FIRST, OPEN_READ);
    char text[20];
    bool sending;
    Keys *keys;

    CHECK(stream_close(s) == OK);
    check_nothing_left();
    CHECK(db_get_text(settings, "state", text, sizeof text, NULL) == OK && strcmp(text, "ended") == 0);
    CHECK(db_get_bool(settings, "sending", &sending) == OK && !sending);
    CHECK(db_get_text(folder, "data/type", text, sizeof text, NULL) == ERROR_GONE);
    CHECK(db_keys_start(folder, "", &keys) == ERROR_GONE);
    CHECK(open_error(FIRST "/settings", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    s = open_now(ONE); /* another one with the same name */
    SETTING("state", "open");
    CHECK(db_get_text(settings, "state", text, sizeof text, NULL) == OK && strcmp(text, "ended") == 0);
    CHECK(db_close(folder) == OK && db_close(settings) == OK && stream_close(s) == OK);
}

static bool hears(Stream *changes)
{
    char nothing[4];
    size_t got;

    return stream_read(changes, nothing, sizeof nothing, &got, SOON_MS) == OK && got == 0;
}

static void test_subscribed(void)
{
    Call call = { .kind = DO_OPEN, .path = "/net/tcp/10.0.0.5:80" };
    Database *folder = open_db("/net/tcp/connections", OPEN_READ);
    Stream *names_changed, *changed;

    CHECK(db_subscribe(folder, "", &names_changed) == OK);
    start_waiting(&call);
    CHECK(hears(names_changed));
    WAIT_SOON(atomic_load(&fakes_open) == 1);
    SETTING("state", "connecting");
    SETTING("from", "none");
    SETTING("address", "10.0.0.5:80");
    Database *settings = open_db(FIRST "/settings", OPEN_READ);
    CHECK(db_subscribe(settings, "state", &changed) == OK);
    CHECK(!is_ready(changed, WAIT_READ, 0));
    let_open();
    CHECK(hears(changed));
    SETTING("state", "open");
    CHECK(finish(&call) == OK);
    break_last();
    CHECK(hears(changed));
    SETTING("state", "failed");
    CHECK(stream_close(call.stream) == OK);
    CHECK(hears(changed) && hears(names_changed));
    CHECK(!is_ready(changed, WAIT_READ, 0) && !is_ready(names_changed, WAIT_READ, 0));
    CHECK(stream_close(changed) == OK && stream_close(names_changed) == OK);
    CHECK(db_close(settings) == OK && db_close(folder) == OK);
    check_nothing_left();
}

static void test_program(void)
{
    const char *args[] = { "use-streams", "n", "/net/tcp/10.0.0.4:80", "", NULL };
    char number_text[12];
    size_t size;
    void *file = program_file("use-streams", &size);
    int number;

    CHECK(process_start_file("use-streams", file, size, &(ProcessArguments){ .args = args }, NULL, NULL,
                             &number) == CODE_OK);
    WAIT_SOON(atomic_load(&fakes_open) == 1);
    snprintf(number_text, sizeof number_text, "%d", number);
    SETTING("program", number_text);
    CHECK(process_end(number) == OK); /* in the middle of its open */
    wait_programs(0);
    check_nothing_left();
    mem_free(file);
}

/* ---- Threads ---- */

static atomic_int busy;

static void run_rounds(void *arg)
{
    int number = (int)(intptr_t)arg;

    for (int i = 0; i < ROUNDS / THREADS; i++) {
        char text[24], back[24];
        size_t got = 0, more;
        Stream *s;

        if (i % 10 == 9)
            CHECK(open_fails("/net/tcp/bad:80", SOON_MS) == ERROR_NETWORK_REFUSED);
        CHECK(stream_open(i % 2 ? ONE : "/net/tcp/two:80", OPEN_WRITE, &s, SOON_MS) == OK);
        if (!s)
            break;
        int size = snprintf(text, sizeof text, "thread %d, round %d", number, i);
        CHECK(stream_write(s, text, (size_t)size, NULL, SOON_MS) == OK);
        while (got < (size_t)size &&
               stream_read(s, back + got, sizeof back - got, &more, SOON_MS) == OK)
            got += more;
        CHECK(got == (size_t)size && memcmp(text, back, got) == 0);
        CHECK(stream_close(s) == OK);
    }
    atomic_fetch_sub(&busy, 1);
}

static void look_at_all(void)
{
    Database *db, *folder = open_db("/net/tcp/connections", OPEN_READ);
    char name[12], path[60], text[64];
    DbValue value = { .text = text, .text_size = sizeof text };
    Keys *keys;

    CHECK(db_keys_start(folder, "", &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK) {
        snprintf(path, sizeof path, "/net/tcp/connections/%s/settings", name);
        Error e = db_open(path, OPEN_READ, &db, NULL, 0);
        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        if (e != OK)
            continue;
        CHECK(db_get_text(db, "state", text, sizeof text, NULL) == OK);
        CHECK(db_get_text(db, "to", text, sizeof text, NULL) == OK);
        CHECK(db_close(db) == OK);
    }
    db_keys_end(keys);
    CHECK(db_close(folder) == OK);
}

static void test_threads(void)
{
    atomic_store(&busy, THREADS);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("rounds", run_rounds, (void *)(intptr_t)i, STACK, PRIORITY_NORMAL));
    while (atomic_load(&busy) > 0) {
        look_at_all();
        thread_sleep(1);
    }
    check_nothing_left();
}

/* Only the board knows how much it used: 0 on the PC. */
static void test_stack(void)
{
    static ThreadInfo list[32];
    char text[60];
    bool found = false;

    size_t count = threads_list(list, 32);
    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "net") == 0) {
            found = true;
            snprintf(text, sizeof text, "net used %zu bytes of its stack\n", list[i].stack_used);
            test_print(text);
            CHECK(list[i].stack_used <= list[i].stack * 3 / 4);
        }
    CHECK(found);
}

static void test_all(void)
{
    test_simple();
    test_addresses();
    test_offline();
    test_most();
    test_closed();
    test_waits();
    test_full();
    test_left_settings();
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    resolver_init();
    modules_init();
    test_no_driver();
    drivers_start(fake_drivers);
    test_program();
    waits_set_stopped(count_sleep); /* only now, since `process` needs its own there */
    test_paths();
    test_all();
    set_events_first(true);
    test_all();
    set_events_first(false);
    test_subscribed();
    test_many_searches();
    test_restarts();

    size_t before = settled_memory();
    test_all();
    test_threads();
    CHECK(settled_memory() == before);
    test_stack();
    test_end();
}

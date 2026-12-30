/* /net/ping, with a network of the test's own, whose answers come when the test says. */
#include "network-driver.h"
#include "process-tests.h"

#include "driver.h"
#include "module.h"
#include "resolver.h"
#include "stream.h"

#define SOON_MS (SOON_US / 1000)
#define STACK 8192
#define ONE "/net/ping/10.0.0.1"
#define MOST 1472 /* bytes of data */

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

static Error send_size(Stream *s, size_t size)
{
    static const char data[MOST + 1];
    size_t written;
    Error e = stream_write(s, data, size, &written, 0);

    CHECK(written == (e == OK ? size : 0));
    return e;
}

static void send_some(Stream *s, int count)
{
    for (int i = 0; i < count; i++)
        CHECK(send_size(s, 56) == OK);
}

static bool reads(Stream *s, const char *expected)
{
    char text[20];
    size_t got;

    return stream_read(s, text, sizeof text, &got, SOON_MS) == OK && got == strlen(expected) &&
           memcmp(text, expected, got) == 0;
}

/* Without waiting. */
static Error read_error(Stream *s)
{
    char text[20];
    size_t got;
    Error e = stream_read(s, text, sizeof text, &got, 0);

    CHECK(e != OK && got == 0);
    return e;
}

static bool is_ready(Stream *s, WaitFor wanted)
{
    StreamWait wait = { .stream = s, .wanted = wanted };

    return stream_wait(&wait, 1, 0) == OK && wait.ready;
}

static void close_all(Stream *s)
{
    CHECK(stream_close(s) == OK);
    CHECK(pings_waiting() == 0); /* cancelled */
    forget_pings();
}

/* ---- The tests ---- */

static void test_opens(void)
{
    CHECK(strcmp(names_in("/net/ping"), "") == 0);
    CHECK(open_fails("/net/ping/one:80", SOON_MS) == ERROR_FILE_BAD_NAME);
    CHECK(open_fails("/net/ping/one/x", SOON_MS) == ERROR_FILE_NOT_FOUND);
    CHECK(open_fails("/net/ping/missing", SOON_MS) == ERROR_NETWORK_NOT_FOUND);
    CHECK(open_fails("/net/ping/silent", 30) == ERROR_TIME_LIMIT);

    Stream *s = open_now("/net/ping/mixed"); /* its first IPv4 address */
    send_some(s, 1);
    CHECK(!pings[0].to.v6 && pings[0].to.bytes[0] == 10 && pings[0].to.bytes[3] == REFUSES);
    close_all(s);
    s = open_now("/net/ping/fd00::1");
    send_some(s, 1);
    CHECK(pings[0].to.v6 && pings[0].to.bytes[0] == 0xfd);
    close_all(s);

    s = NULL;
    CHECK(stream_open(ONE, OPEN_READ, &s, SOON_MS) == OK);
    CHECK(send_size(s, 1) == ERROR_FILE_READ_ONLY);
    close_all(s);

    set_online(false);
    CHECK(open_fails(ONE, SOON_MS) == ERROR_NETWORK_NONE);
    CHECK(open_fails("/net/ping/one", SOON_MS) == ERROR_NETWORK_NONE);
    close_all(open_now("/net/ping/localhost"));
    set_online(true);
}

static void test_answers(void)
{
    Stream *s = open_now(ONE), *other = open_now(ONE);

    CHECK(is_ready(s, WAIT_WRITE) && !is_ready(s, WAIT_READ) && read_error(s) == ERROR_TIME_LIMIT);
    send_some(s, 4);
    CHECK(!is_ready(s, WAIT_READ));
    answer_ping(2, OK, 30000);
    answer_ping(0, OK, 12400);
    answer_ping(3, OK, 7000); /* 1 is lost */
    CHECK(is_ready(s, WAIT_READ) && !is_ready(other, WAIT_READ));
    CHECK(reads(s, "30.0") && reads(s, "12.4") && reads(s, "7.0"));
    CHECK(read_error(s) == ERROR_TIME_LIMIT);
    answer_ping(1, OK, 900000); /* not so lost */
    CHECK(reads(s, "900.0"));
    CHECK(stream_close(other) == OK);
    close_all(s);
}

static void test_times(void)
{
    static const struct {
        uint32_t us;
        const char *text;
    } times[] = { { 0, "0.0" },         { 49, "0.0" },           { 50, "0.1" },
                  { 949, "0.9" },       { 950, "1.0" },          { 1234560, "1234.6" },
                  { UINT32_MAX, "4294967.3" } };
    Stream *s = open_now(ONE);
    char text[4];
    size_t got;

    for (size_t i = 0; i < sizeof times / sizeof times[0]; i++) {
        send_some(s, 1);
        answer_ping((int)i, OK, times[i].us);
        CHECK(reads(s, times[i].text));
    }
    forget_pings();
    send_some(s, 1);
    answer_ping(0, OK, 123400);
    CHECK(stream_read(s, text, 4, &got, 0) == ERROR_STREAM_MESSAGE_TOO_LONG && got == 5);
    CHECK(reads(s, "123.4")); /* it stayed */
    close_all(s);
}

static void test_sizes(void)
{
    Stream *s = open_now(ONE);

    CHECK(send_size(s, 0) == OK && send_size(s, 1) == OK && send_size(s, MOST) == OK);
    CHECK(pings_sent == 3 && pings[0].size == 0 && pings[1].size == 1 && pings[2].size == MOST);
    CHECK(send_size(s, MOST + 1) == ERROR_BAD_REQUEST && pings_sent == 3);
    close_all(s);
}

static void test_too_many(void)
{
    Stream *s = open_now(ONE);
    int cancelled = atomic_load(&cancels);

    send_some(s, 8);
    CHECK(pings_waiting() == 8);
    send_some(s, 1); /* never waits: the first is given up */
    CHECK(pings_waiting() == 8 && !pings[0].owner && atomic_load(&cancels) == cancelled + 1);

    /* The same for an answer that nobody read. */
    answer_ping(1, OK, 1000);
    answer_ping(8, OK, 8000);
    send_some(s, 1);
    CHECK(pings_waiting() == 7 && atomic_load(&cancels) == cancelled + 1);
    CHECK(reads(s, "8.0") && read_error(s) == ERROR_TIME_LIMIT);
    close_all(s);
    CHECK(atomic_load(&cancels) == cancelled + 8);
}

static void test_errors(void)
{
    Stream *s = open_now(ONE);

    send_some(s, 3);
    answer_ping(0, ERROR_NETWORK_UNREACHABLE, 0);
    answer_ping(1, OK, 5000);
    answer_ping(2, ERROR_NETWORK_UNREACHABLE, 0);
    CHECK(is_ready(s, WAIT_READ));
    CHECK(read_error(s) == ERROR_NETWORK_UNREACHABLE && reads(s, "5.0"));
    CHECK(read_error(s) == ERROR_NETWORK_UNREACHABLE && read_error(s) == ERROR_TIME_LIMIT);

    /* What the driver knows at once: that nobody can be reached is still told by the read. */
    set_ping_error(ERROR_NETWORK_UNREACHABLE);
    CHECK(send_size(s, 1) == OK && read_error(s) == ERROR_NETWORK_UNREACHABLE);
    set_ping_error(ERROR_NO_MEMORY);
    CHECK(send_size(s, 1) == ERROR_NO_MEMORY && read_error(s) == ERROR_TIME_LIMIT);
    set_ping_error(OK);
    close_all(s);
}

typedef struct {
    Stream *stream;
    Error error;
    atomic_bool over;
} Reader;

static void run_read(void *arg)
{
    Reader *r = arg;
    char text[20];

    r->error = stream_read(r->stream, text, sizeof text, NULL, FOREVER);
    atomic_store(&r->over, true);
}

/* Who waits is told, and the stream goes on with the new driver. */
static void test_restart(void)
{
    Stream *s = open_now(ONE);
    Reader reader = { .stream = s };

    send_some(s, 2);
    answer_ping(0, OK, 1000);
    CHECK(reads(s, "1.0"));
    CHECK(thread_create("read", run_read, &reader, STACK, PRIORITY_NORMAL));
    thread_sleep(20); /* so that it probably waits already */
    CHECK(!atomic_load(&reader.over));
    CHECK(driver_restart(&fake_driver.common) == OK);
    WAIT_SOON(atomic_load(&reader.over));
    CHECK(atomic_load(&reader.over) && reader.error == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(read_error(s) == ERROR_TIME_LIMIT); /* once */
    send_some(s, 1);
    answer_ping(0, OK, 2000);
    CHECK(reads(s, "2.0"));
    close_all(s);
}

/* The answer comes before the driver's call returns. */
static void test_events_first(void)
{
    Stream *s;

    set_events_first(true);
    s = open_now("/net/ping/one");
    CHECK(send_size(s, 5) == OK && reads(s, "0.5"));
    close_all(s);
    set_events_first(false);
}

static void test_all(void)
{
    test_opens();
    test_answers();
    test_times();
    test_sizes();
    test_too_many();
    test_errors();
    test_events_first();
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    resolver_init();
    modules_init();
    CHECK(open_fails(ONE, SOON_MS) == ERROR_NETWORK_NONE);
    drivers_start(fake_drivers);
    test_all();
    test_restart();

    size_t before = settled_memory();
    test_all();
    CHECK(settled_memory() == before);
    test_end();
}

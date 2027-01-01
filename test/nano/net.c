/* /net over real Wi-Fi: the network of bringup/wifi/network.txt, joined through /net/wifi/known. Without that
 * file it checks nothing.
 * net:use is refused, joins, and uses the network and the internet; net:many opens many connections; net:restart
 * restarts the C6. By hand, since it takes almost the 30 s of a test: net:password, refused by the access point. */
#include "net-join.h"

#include "build/tests.h"
#include "c6.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "net/net-clock.h"

#define LIMIT_MS 20000
#define STACK 8192
#define IN_A_ROW 20
#define AT_ONCE 10
#define CLOCK_MS 12000 /* it waits at most 5 s for the address of the server, and 5 for its answer */
#define MEMORY_SLACK 1024
#define OLD_CONNECTION 204

/* ---- Help ---- */

/* To the router's port for names, which is open. NULL after a failed check. */
static Stream *visit_router(void)
{
    char path[80];
    Stream *s;

    snprintf(path, sizeof path, "/net/tcp/%s:53", router);
    Error e = stream_open(path, OPEN_WRITE, &s, LIMIT_MS);
    if (e != OK)
        log_error("test", "the router: %s", error_text(e));
    CHECK(e == OK);
    return s;
}

static size_t free_internal(void)
{
    thread_sleep(300); /* the threads that ended give their memory back */
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

/* ---- The tests ---- */

/* One under 8 letters is refused by the board itself, at once, and so tried 3 times too. */
static void test_wrong_password(const char *wrong)
{
    add_network(wrong);
    log_info("test", "why: %s", of_network("error"));
    CHECK(is_state("failed") && strcmp(of_network("error"), error_text(ERROR_WIFI_WRONG_PASSWORD)) == 0);
    CHECK(!has_address());
}

static void test_ping(void)
{
    static const char data[56];
    char path[80], time[16];
    size_t got = 0;
    Stream *ping;

    snprintf(path, sizeof path, "/net/ping/%s", router);
    CHECK(stream_open(path, OPEN_WRITE, &ping, LIMIT_MS) == OK);
    CHECK(stream_write(ping, data, sizeof data, NULL, 0) == OK);
    CHECK(stream_read(ping, time, sizeof time - 1, &got, LIMIT_MS) == OK && got > 0);
    time[got] = '\0';
    log_info("test", "ping of the router: %s ms", time);
    CHECK(stream_close(ping) == OK);
}

static void test_page(void)
{
    static const char question[] = "HEAD / HTTP/1.0\r\nHost: example.com\r\n\r\n";
    char answer[64] = "";
    Stream *page;

    Error e = stream_open("/net/tcp/example.com:80", OPEN_WRITE, &page, LIMIT_MS);
    CHECK(e == OK);
    if (e != OK)
        return;
    CHECK(stream_write(page, question, sizeof question - 1, NULL, LIMIT_MS) == OK);
    CHECK(stream_read(page, answer, sizeof answer - 1, NULL, LIMIT_MS) == OK);
    answer[strcspn(answer, "\r\n")] = '\0';
    log_info("test", "example.com: %s", answer);
    CHECK(strncmp(answer, "HTTP/1.", 7) == 0);
    CHECK(stream_close(page) == OK);
}

static bool clock_is_set(void)
{
    bool trusted = false;
    Database *clock = open_db("/dev/clock", OPEN_READ);

    CHECK(db_get_bool(clock, "trusted", &trusted) == OK);
    db_abandon(clock);
    return trusted;
}

/* An empty start asks nobody until now. */
static void test_clock(void)
{
    uint64_t start_us = time_now_us();

    CHECK(!clock_is_set());
    net_clock_turn_on();
    while (!clock_is_set() && since_ms(start_us) < CLOCK_MS)
        thread_sleep(20);
    if (clock_is_set())
        log_info("test", "the clock is set after %u ms", since_ms(start_us));
    else
        log_info("test", "NO TIME SERVER: the clock isn't set");
}

/* What isn't there isn't this computer's fault. */
static void test_internet(void)
{
    char addresses[48];
    Database *db;

    Error e = db_open("/net/names/example.com", OPEN_READ, &db, NULL, LIMIT_MS);
    if (e != OK) {
        log_info("test", "NO INTERNET: the router answers, but example.com isn't found: %s", error_text(e));
        return;
    }
    CHECK(db_get_text(db, "addresses/0", addresses, sizeof addresses, NULL) == OK);
    log_info("test", "example.com is %s", addresses);
    CHECK(db_close(db) == OK);
    test_page();
    test_clock();
}

static void test_name_of_address(void)
{
    char path[80];
    Database *db;

    snprintf(path, sizeof path, "/net/names/%s", router);
    CHECK(db_open(path, OPEN_READ, &db, NULL, LIMIT_MS) == ERROR_NOT_SUPPORTED);
}

static void visit_many(void)
{
    Stream *all[AT_ONCE];
    uint64_t start_us = time_now_us();

    for (int i = 0; i < IN_A_ROW; i++) {
        Stream *s = visit_router();
        if (s)
            CHECK(stream_close(s) == OK);
    }
    log_info("test", "%d connections in a row: %u ms", IN_A_ROW, since_ms(start_us));
    start_us = time_now_us();
    for (int i = 0; i < AT_ONCE; i++)
        all[i] = visit_router();
    log_info("test", "%d at once: %u ms", AT_ONCE, since_ms(start_us));
    for (int i = 0; i < AT_ONCE; i++)
        if (all[i])
            CHECK(stream_close(all[i]) == OK);
}

static void test_many(void)
{
    visit_many(); /* what is made only once */
    size_t before = free_internal(), all_before = mem_free_size();
    visit_many();
    size_t after = free_internal(), all_after = mem_free_size();
    log_info("test", "free: internal %u bytes, then %u; in all %u, then %u", (unsigned)before, (unsigned)after,
             (unsigned)all_before, (unsigned)all_after);
    CHECK(after + MEMORY_SLACK >= before);
    /* Each leaves an old connection in lwIP, for 2 minutes. */
    CHECK(all_after + MEMORY_SLACK + (IN_A_ROW + AT_ONCE) * OLD_CONNECTION >= all_before);
}

static Stream *reading;
static _Atomic(Error) read_error;
static atomic_bool read_over;

static void read_for_ever(void *arg)
{
    char byte;

    (void)arg;
    atomic_store(&read_error, stream_read(reading, &byte, 1, NULL, FOREVER));
    atomic_store(&read_over, true);
}

static void test_restart(void)
{
    Stream *s;

    reading = visit_router();
    if (!reading)
        return;
    CHECK(thread_create("read", read_for_ever, NULL, STACK, PRIORITY_NORMAL));
    thread_sleep(100);
    CHECK(!atomic_load(&read_over));

    uint64_t start_us = time_now_us();
    CHECK(driver_restart(&c6_driver) == OK);
    WAIT_SOON(atomic_load(&read_over));
    CHECK(atomic_load(&read_over) && atomic_load(&read_error) == ERROR_NETWORK_CONNECTION_LOST);
    log_info("test", "the reader: %s, before %u ms", error_text(atomic_load(&read_error)), since_ms(start_us));
    CHECK(stream_write(reading, "x", 1, NULL, LIMIT_MS) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(stream_close(reading) == OK);
    CHECK(!is_state("connected"));

    WAIT_SOON(is_state("connected"));
    CHECK(is_state("connected"));
    log_info("test", "joined again %u ms after the restart", since_ms(start_us));
    wait_address();
    s = visit_router();
    if (s)
        CHECK(stream_close(s) == OK);
}

void kernel_main(void)
{
    if (!read_network()) {
        log_info("test", "SKIPPED: there is no bringup/wifi/network.txt");
        test_end();
    }
    start_net();
    if (strcmp(test_argument, "password") == 0) {
        test_wrong_password("not the password");
    } else {
        if (strcmp(test_argument, "use") == 0)
            test_wrong_password("1234567");
        join();
        if (strcmp(test_argument, "many") == 0) {
            test_many();
        } else if (strcmp(test_argument, "restart") == 0) {
            test_restart();
        } else {
            test_ping();
            test_internet();
            test_name_of_address();
        }
    }
    end_net();
}

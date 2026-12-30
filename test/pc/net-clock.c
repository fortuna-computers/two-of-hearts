/* The clock from the internet, with an NTP server of this test on this PC. The cable has a fixed address, so that
 * the PC needs no network. Nobody else is ever asked. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "database.h"
#include "driver.h"
#include "log.h"
#include "module.h"
#include "net/net-clock.h"
#include "part.h"
#include "pc.h"
#include "platform_limits.h"
#include "resolver.h"
#include "settings.h"
#include "test.h"

#define SECONDS_1900_TO_1970 2208988800u
#define DAY 1798588800 /* 2026-12-30, in seconds since 1970 */
#define FIRST_MS 50
#define MOST_MS 200
#define NEVER_MS (60 * 60 * 1000)

static Driver *const drivers[] = { &network_driver.common, &rtc_driver.common, NULL };
static char log_text[LOG_SIZE + 1];

/* ---- The server ---- */

typedef enum { RIGHT, SILENT, WRONG } Kind;

typedef struct {
    int fd;
    char name[24]; /* for clock_server */
    atomic_int kind;
    atomic_int asked;
    atomic_int seconds; /* the time that it tells */
    _Atomic uint64_t last_us, wait_us; /* when it was last asked, and how long after the one before */
} Server;
static Server first, second;

static void run_server(void *arg)
{
    Server *s = arg;
    uint8_t packet[100];
    struct sockaddr_in from;

    for (;;) {
        socklen_t length = sizeof from;
        ssize_t size = recvfrom(s->fd, packet, sizeof packet, 0, (struct sockaddr *)&from, &length);
        if (size < 0)
            continue;
        CHECK(size == NTP_SIZE && packet[0] == 0x23);
        uint64_t now_us = time_now_us();
        atomic_store(&s->wait_us, now_us - atomic_load(&s->last_us));
        atomic_store(&s->last_us, now_us);
        int kind = atomic_load(&s->kind);
        uint32_t seconds = htonl((uint32_t)atomic_load(&s->seconds) + SECONDS_1900_TO_1970);
        memcpy(packet + 24, packet + 40, 8);
        memset(packet + 40, 0, 8);
        packet[0] = 4 << 3 | 4;
        packet[1] = kind == WRONG ? 0 : 2;
        memcpy(packet + 32, &seconds, 4);
        memcpy(packet + 40, &seconds, 4);
        if (kind != SILENT)
            CHECK(sendto(s->fd, packet, NTP_SIZE, 0, (struct sockaddr *)&from, length) == NTP_SIZE);
        atomic_fetch_add(&s->asked, 1);
    }
}

static void start_server(Server *s, Kind kind, int seconds)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t size = sizeof address;

    s->fd = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK(bind(s->fd, (struct sockaddr *)&address, size) == 0);
    CHECK(getsockname(s->fd, (struct sockaddr *)&address, &size) == 0);
    snprintf(s->name, sizeof s->name, "127.0.0.1:%u", ntohs(address.sin_port));
    atomic_store(&s->kind, kind);
    atomic_store(&s->seconds, seconds);
    CHECK(thread_create("server", run_server, s, 0, PRIORITY_NORMAL));
}

/* ---- Help ---- */

static int logged(const char *text)
{
    int times = 0;

    log_text[log_read(log_text, LOG_SIZE)] = '\0';
    for (const char *at = log_text; (at = strstr(at, text)); at++)
        times++;
    return times;
}

static Database *open_now(const char *path)
{
    Database *db;

    if (db_open(path, OPEN_WRITE, &db, NULL, 0) != OK) {
        CHECK(!"the database opens");
        test_end();
    }
    return db;
}

static void set_server(const char *name)
{
    Database *db = open_now("/net/settings");

    CHECK(db_set_text(db, "clock_server", name) == OK && db_close(db) == OK);
}

static void set_on(bool on)
{
    Database *db = open_now("/net/settings");

    CHECK(db_set_bool(db, "set_clock", on) == OK && db_close(db) == OK);
}

static bool is_trusted(void)
{
    bool trusted = false;
    Database *db = open_now("/dev/clock");

    CHECK(db_get_bool(db, "trusted", &trusted) == OK && db_close(db) == OK);
    return trusted;
}

/* Is it the time of the server, or up to a minute later? */
static bool clock_is(int seconds)
{
    int64_t now = 0;
    Database *db = open_now("/dev/clock");

    CHECK(db_get_int(db, "time_us", &now) == OK && db_close(db) == OK);
    now -= INT64_C(1000000) * seconds;
    return now >= 0 && now < SOON_US;
}

static bool is_connected(void)
{
    bool connected = false;
    Database *db = open_now("/net/interfaces/ethernet");

    CHECK(db_get_bool(db, "connected", &connected) == OK && db_close(db) == OK);
    return connected;
}

static bool part_is(const char *name, const char *expected)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("net"), name, &value) && part_value_read(&value, &data) == OK);
    return strcmp(data.text, expected) == 0;
}

static void wait_asked(Server *s, int times)
{
    WAIT_SOON(atomic_load(&s->asked) >= times);
    CHECK(atomic_load(&s->asked) >= times);
}

static void wait_clock(int seconds)
{
    WAIT_SOON(clock_is(seconds) && part_is("clock_error", ""));
    CHECK(clock_is(seconds) && part_is("clock_error", "") && !part_is("clock_set", "never"));
}

/* ---- The tests, each from where the one before ends ---- */

static void test_off_at_first(void)
{
    thread_sleep(100);
    CHECK(atomic_load(&first.asked) == 0 && part_is("clock_set", "never"));
}

static void test_set(void)
{
    net_clock_turn_on();
    wait_clock(DAY);
    CHECK(is_trusted() && atomic_load(&first.asked) == 1 && logged("clock: set by 127.0.0.1:") == 1);
    CHECK(logged(" s forward\n") + logged(" s back\n") == 1);
}

/* Then it waits longer each time, and says so once. */
static void test_wrong_then_right(void)
{
    int before = atomic_load(&first.asked);

    atomic_store(&first.kind, WRONG);
    set_on(false);
    set_on(true);
    wait_asked(&first, before + 2);
    CHECK(atomic_load(&first.wait_us) >= FIRST_MS * 1000);
    wait_asked(&first, before + 3);
    CHECK(atomic_load(&first.wait_us) >= 2 * FIRST_MS * 1000);
    wait_asked(&first, before + 5);
    CHECK(atomic_load(&first.wait_us) >= MOST_MS * 1000);
    CHECK(part_is("clock_error", "the server refuses to answer"));
    CHECK(logged("the server refuses to answer") == 1);
    atomic_store(&first.seconds, DAY + 86400);
    atomic_store(&first.kind, RIGHT);
    wait_clock(DAY + 86400);
}

static void test_off(void)
{
    set_on(false);
    int before = atomic_load(&first.asked);
    net_clock_set_waits(FIRST_MS, MOST_MS, FIRST_MS);
    set_server(second.name);
    set_server(first.name);
    thread_sleep(3 * FIRST_MS);
    CHECK(atomic_load(&first.asked) == before && atomic_load(&second.asked) == 0);
}

/* Again and again, as once a day. */
static void test_again(void)
{
    int before = atomic_load(&first.asked);

    set_on(true);
    wait_asked(&first, before + 3);
    CHECK(atomic_load(&first.wait_us) >= FIRST_MS * 1000);
    net_clock_set_waits(FIRST_MS, MOST_MS, NEVER_MS);
    set_on(false);
    set_on(true);
}

static void test_other_server(void)
{
    atomic_store(&second.seconds, DAY + 2 * 86400);
    set_server(second.name);
    wait_clock(DAY + 2 * 86400);
    CHECK(atomic_load(&second.asked) == 1);
}

static void test_network_comes_back(void)
{
    network_set_connected(NETWORK_ETHERNET, false);
    WAIT_SOON(!is_connected());
    CHECK(!is_connected());
    set_on(false); /* so that the cable alone isn't what asks nobody here */
    set_on(true);
    thread_sleep(100);
    CHECK(atomic_load(&second.asked) == 1);
    atomic_store(&second.seconds, DAY + 3 * 86400);
    network_set_connected(NETWORK_ETHERNET, true);
    wait_clock(DAY + 3 * 86400);
    CHECK(atomic_load(&second.asked) == 2);
}

/* It gives up after 5 s. Another server is then asked at once, and not after the wait. */
static void test_silent(void)
{
    net_clock_set_waits(NEVER_MS, NEVER_MS, NEVER_MS);
    atomic_store(&first.kind, SILENT);
    set_server(first.name);
    WAIT_SOON(part_is("clock_error", error_text(ERROR_TIME_LIMIT)));
    CHECK(part_is("clock_error", error_text(ERROR_TIME_LIMIT)) && clock_is(DAY + 3 * 86400));
    atomic_store(&second.seconds, DAY + 4 * 86400);
    set_server(second.name);
    wait_clock(DAY + 4 * 86400);
}

void kernel_main(void)
{
    log_start();
    start_server(&first, RIGHT, DAY);
    start_server(&second, RIGHT, DAY);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    net_clock_set_waits(FIRST_MS, MOST_MS, NEVER_MS);
    settings_start(); /* without a card */
    set_server(first.name);
    Database *ethernet = open_now("/net/interfaces/ethernet");
    CHECK(db_set_bool(ethernet, "automatic", false) == OK && db_set_text(ethernet, "address", "10.0.0.9") == OK);
    CHECK(db_set_int(ethernet, "prefix", 24) == OK && db_close(ethernet) == OK);
    test_off_at_first();
    test_set();
    test_wrong_then_right();
    test_off();
    test_again();
    test_other_server();
    test_network_comes_back();
    test_silent();
    drivers_stop();
    test_end();
}

/* The driver wifi, with a real network: bringup/wifi/network.txt, whose first line is the name and
 * second the password. Without that file it checks nothing. Never put them in a message: the log is kept.
 * wifi searches, wifi:join joins and is refused, wifi:use uses the network and leaves it, wifi:restart
 * restarts the C6. By hand: wifi:dead holds the C6 in reset while joined. */
#include "wifi.h"

#include <inttypes.h>
#include <string.h>

#include "build/tests.h"
#include "c6.h"
#include "esp_heap_caps.h"
#include "log.h"
#include "nano.h"
#include "network.h"
#include "network-common.h"
#include "test.h"

/* The build puts it only in this test, never in the kernel. */
static const char network_file[] = {
#if __has_include("../../bringup/wifi/network.txt")
#embed "../../bringup/wifi/network.txt" suffix(,)
#endif
    '\0'
};

#define COMES_US (32 * 1000 * 1000) /* a join takes at most 30 s */
#define MEMORY_SLACK 2048
#define NOBODYS "two of hearts: nobody's network"
#define SEARCH_S 4

static Driver *const list[] = { &network_driver.common, &c6_driver, &wifi_driver.common, NULL };
static char name[33], password[65];

/* ---- The module ---- */

static _Atomic(Device *) wifi;
static atomic_int added, nearby, ours, repeated, ended, joins, dropped, wrong;
static _Atomic(Error) joined_error;
static atomic_int our_signal;
static atomic_uint_fast64_t last_ours_us;

static void wifi_added(Device *d)
{
    atomic_store(&wifi, d);
    atomic_fetch_add(&added, 1);
}

static void wifi_removed(Device *d, bool restarting)
{
    (void)restarting;
    if (d != atomic_load(&wifi))
        atomic_fetch_add(&wrong, 1);
    atomic_store(&wifi, NULL);
}

static void nearby_event(Device *d, const WifiNetwork *found)
{
    if (d != atomic_load(&wifi) || !found->name[0] || found->signal >= 0 || found->signal < -110)
        atomic_fetch_add(&wrong, 1);
    atomic_fetch_add(&nearby, 1);
    if (strcmp(found->name, name) != 0)
        return;
    /* A round takes over a second, and its events come together. */
    uint64_t now_us = time_now_us();
    if (atomic_load(&ours) > 0 && now_us - atomic_load(&last_ours_us) < 500 * 1000)
        atomic_fetch_add(&repeated, 1);
    atomic_store(&last_ours_us, now_us);
    atomic_store(&our_signal, found->signal);
    if (!found->needs_password)
        atomic_fetch_add(&wrong, 1);
    atomic_fetch_add(&ours, 1);
}

static void search_ended_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&ended, 1);
}

static void joined_event(Device *d, Error error)
{
    (void)d;
    atomic_store(&joined_error, error);
    atomic_fetch_add(&joins, 1);
}

static void dropped_event(Device *d)
{
    (void)d;
    atomic_fetch_add(&dropped, 1);
}

static WifiEvents wifi_events = {
    .common = { "wifi", wifi_added, wifi_removed },
    .nearby_event = nearby_event,
    .search_ended_event = search_ended_event,
    .joined_event = joined_event,
    .dropped_event = dropped_event,
};

/* ---- Helpers ---- */

static unsigned since_ms(uint64_t start_us)
{
    return (unsigned)((time_now_us() - start_us) / 1000);
}

/* Returns how long it took. */
#define WAIT_FOR(condition)                                       \
    ({                                                            \
        uint64_t start_ = time_now_us();                          \
        while (!(condition) && time_now_us() - start_ < COMES_US) \
            thread_sleep(5);                                      \
        CHECK(condition);                                         \
        since_ms(start_);                                         \
    })

static void sleep_ms(uint32_t ms)
{
    uint64_t start_us = time_now_us();

    while (since_ms(start_us) < ms)
        thread_sleep(10);
}

static size_t free_memory(void)
{
    sleep_ms(300); /* the threads that ended give their memory back */
    threads_free_ended();
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

static Device *wait_device(void)
{
    WAIT_FOR(atomic_load(&wifi));
    Device *d = atomic_load(&wifi);
    if (!d)
        test_end();
    return d;
}

/* False without the file. */
static bool read_network(void)
{
    const char *second = strchr(network_file, '\n');

    if (!second)
        return false;
    second++;
    size_t length = strcspn(network_file, "\r\n"), password_length = strcspn(second, "\r\n");
    if (length == 0 || length >= sizeof name || password_length == 0 || password_length >= sizeof password) {
        CHECK(!"network.txt has a name and a password that fit");
        return false;
    }
    memcpy(name, network_file, length);
    memcpy(password, second, password_length);
    return true;
}

static bool has_address(void)
{
    NetworkInterface i = read_interface(NETWORK_WIFI);

    return i.connected && !is_zero(&i.address);
}

static Error join(Device *d, const char *with_name, const char *with_password)
{
    int before = atomic_load(&joins);
    uint64_t start_us = time_now_us();

    CHECK(wifi_join(d, with_name, with_password) == OK);
    CHECK(since_ms(start_us) < 100);
    unsigned took_ms = WAIT_FOR(atomic_load(&joins) > before);
    CHECK(atomic_load(&joins) == before + 1);
    Error e = atomic_load(&joined_error);
    log_info("test", "answered in %u ms: %s", took_ms, e == OK ? "joined" : error_text(e));
    return e;
}

static void join_ours(Device *d)
{
    uint64_t start_us = time_now_us();

    CHECK(join(d, name, password) == OK);
    WAIT_FOR(has_address());
    NetworkInterface i = read_interface(NETWORK_WIFI);
    log_info("test", "an address after %u ms", since_ms(start_us));
    CHECK(i.automatic && !is_zero(&i.gateway) && i.prefix > 0 && i.prefix < 32);
}

/* ---- The tests ---- */

static void test_off(Device *d)
{
    int signal;

    CHECK(strcmp(d->name, "ESP32-C6 Wi-Fi") == 0);
    CHECK(wifi_search(d, 1) == ERROR_BAD_REQUEST);
    CHECK(wifi_stop_search(d) == ERROR_BAD_REQUEST);
    CHECK(wifi_join(d, name, password) == ERROR_BAD_REQUEST);
    CHECK(wifi_leave(d) == ERROR_BAD_REQUEST);
    CHECK(wifi_signal(d, &signal) == ERROR_BAD_REQUEST);
    CHECK(wifi_set_on(d, false) == OK);
    CHECK(wifi_set_country(d, "br") == ERROR_BAD_REQUEST);
    CHECK(wifi_set_country(d, "BRA") == ERROR_BAD_REQUEST);
    CHECK(wifi_set_country(d, "US") == OK);
    CHECK(wifi_set_on(d, true) == OK && wifi_set_on(d, true) == OK);
    CHECK(wifi_set_country(d, "US") == ERROR_BAD_REQUEST);
}

static void test_search(Device *d)
{
    CHECK(wifi_search(d, 0) == ERROR_BAD_REQUEST);
    CHECK(wifi_search(d, SEARCH_S) == OK);
    CHECK(wifi_search(d, SEARCH_S) == ERROR_BAD_REQUEST);
    unsigned took_ms = WAIT_FOR(atomic_load(&ended) > 0);
    log_info("test", "a search of %d s took %u ms: ours %d times, %d dBm; %d events in all", SEARCH_S, took_ms,
             atomic_load(&ours), atomic_load(&our_signal), atomic_load(&nearby));
    CHECK(took_ms >= SEARCH_S * 1000 - 100 && took_ms < SEARCH_S * 1000 + 3000);
    CHECK(atomic_load(&ours) >= 1 && atomic_load(&repeated) == 0);

    /* Too short for a whole round, which it waits for. */
    int ours_before = atomic_load(&ours), nearby_before;
    CHECK(wifi_search(d, 1) == OK);
    took_ms = WAIT_FOR(atomic_load(&ended) > 1);
    log_info("test", "one of 1 s took %u ms", took_ms);
    CHECK(atomic_load(&ours) == ours_before + 1);

    /* Stopped: nothing comes after it. */
    CHECK(wifi_search(d, 1) == OK);
    sleep_ms(500);
    CHECK(wifi_stop_search(d) == OK);
    nearby_before = atomic_load(&nearby);
    sleep_ms(3000);
    CHECK(atomic_load(&ended) == 2 && atomic_load(&nearby) == nearby_before);
}

static void test_refused(Device *d)
{
    int before;

    CHECK(join(d, NOBODYS, "12345678") == ERROR_WIFI_NOT_IN_RANGE);
    CHECK(join(d, name, "1234567") == ERROR_WIFI_WRONG_PASSWORD); /* too short for any network */
    CHECK(join(d, name, "not the password") == ERROR_WIFI_WRONG_PASSWORD);
    CHECK(!read_interface(NETWORK_WIFI).connected);

    /* Given up at once: no answer. */
    before = atomic_load(&joins);
    CHECK(wifi_join(d, NOBODYS, NULL) == OK);
    sleep_ms(200);
    CHECK(wifi_leave(d) == OK);
    /* Another one takes its place: one answer, that of the last. */
    CHECK(wifi_join(d, NOBODYS, NULL) == OK);
    sleep_ms(200);
    join_ours(d);
    CHECK(atomic_load(&joins) == before + 1);
}

/* These need the internet, which isn't this computer's fault. */
static void test_internet(void)
{
    static Events found, connection;
    static const char question[] = "HEAD / HTTP/1.0\r\nHost: example.com\r\n\r\n";
    NetworkConnection *c = NULL;
    char answer[64] = "";
    size_t got = 0;

    Error e = find("example.com", &found);
    if (e != OK) {
        log_info("test", "NO INTERNET: the gateway answers, but example.com isn't found: %s", error_text(e));
        return;
    }
    NetworkAddress to = found.address;
    to.port = 80;
    CHECK(network_connect(current, NULL, &to, &connection, &c) == OK);
    if (!c || !wait_past(&connection.connected, 0))
        return;
    CHECK(network_send(current, c, question, sizeof question - 1, &got) == OK && got == sizeof question - 1);
    CHECK(receive_some(c, &connection, answer, sizeof answer - 1, &got) == OK);
    answer[strcspn(answer, "\r\n")] = '\0';
    log_info("test", "example.com: %s", answer);
    CHECK(strncmp(answer, "HTTP/1.", 7) == 0);
    close_it(c, &connection);
}

static void test_use(Device *d)
{
    static Events pinged, connection;
    NetworkInterface i = read_interface(NETWORK_WIFI);
    NetworkConnection *c = NULL;
    int signal = 0;

    CHECK(wifi_signal(d, &signal) == OK && signal < 0 && signal > -100);
    CHECK(network_ping(current, &i.gateway, 32, &pinged) == OK);
    if (wait_past(&pinged.ping, 0))
        CHECK(pinged.error == OK);
    log_info("test", "%d dBm, and the gateway answers", signal);
    test_internet();

    /* Also while searching, the network stays. */
    int ended_before = atomic_load(&ended), ours_before = atomic_load(&ours);
    CHECK(wifi_search(d, 1) == OK);
    WAIT_FOR(atomic_load(&ended) > ended_before);
    CHECK(atomic_load(&ours) == ours_before + 1);
    CHECK(read_interface(NETWORK_WIFI).connected && atomic_load(&dropped) == 0);

    /* Leaving breaks an open connection: to the gateway, whose port for names is open. */
    NetworkAddress to = i.gateway;
    to.port = 53;
    CHECK(network_connect(current, NULL, &to, &connection, &c) == OK);
    if (!c || !wait_past(&connection.connected, 0))
        return;
    CHECK(wifi_leave(d) == OK);
    unsigned took_ms = WAIT_FOR(count(&connection.failed) == 1);
    log_info("test", "left: the connection broke after %u ms", took_ms);
    CHECK(took_ms < 1000);
    CHECK(!read_interface(NETWORK_WIFI).connected);
    CHECK(wifi_signal(d, &signal) == ERROR_BAD_REQUEST);
    close_it(c, &connection);

    /* Off and on, straight from the network. */
    join_ours(d);
    CHECK(wifi_set_on(d, false) == OK);
    CHECK(wifi_leave(d) == ERROR_BAD_REQUEST);
    WAIT_FOR(!read_interface(NETWORK_WIFI).connected);
    CHECK(wifi_set_on(d, true) == OK);
    join_ours(d);
    CHECK(atomic_load(&dropped) == 0);
}

static void restart_c6(void)
{
    int before = atomic_load(&added);
    uint64_t start_us = time_now_us();

    CHECK(driver_restart(&c6_driver) == OK);
    unsigned took_ms = since_ms(start_us);
    WAIT_FOR(atomic_load(&added) == before + 1);
    log_info("test", "restarted in %u ms, there again after %u", took_ms, since_ms(start_us));
}

static void test_restarts(size_t at_start)
{
    size_t first = 0;

    for (int round = 0; round < 3; round++) {
        Device *d = wait_device();
        int signal;

        CHECK(wifi_signal(d, &signal) == ERROR_BAD_REQUEST);
        CHECK(!read_interface(NETWORK_WIFI).connected);
        if (round == 0)
            log_info("test", "internal memory: the C6 and wifi take %d bytes", (int)(at_start - free_memory()));
        CHECK(wifi_set_on(d, true) == OK);
        join_ours(d);
        size_t now = free_memory();
        log_info("test", "%d: joined, %u bytes of internal memory free, %d less than at the start", round,
                 (unsigned)now, (int)(at_start - now));
        if (round == 0)
            first = now;
        CHECK(now + MEMORY_SLACK >= first && now <= first + MEMORY_SLACK);
        restart_c6();
    }
}

/* Everything that waits for the C6 has to end. */
static void test_dead(Device *d)
{
    int signal;

    CHECK(wifi_set_on(d, true) == OK);
    join_ours(d);
    c6_hold_reset(true);
    sleep_ms(500);
    uint64_t start_us = time_now_us();
    Error e = wifi_signal(d, &signal);
    log_info("test", "the signal, after %u ms: %s", since_ms(start_us), error_text(e));
    c6_hold_reset(false);
    int before = atomic_load(&added);
    WAIT_FOR(atomic_load(&added) > before || atomic_load(&wifi));
    sleep_ms(8000);
    log_info("test", "c6 is %s", c6_ready() ? "ready" : "not ready");
    d = wait_device();
    CHECK(!read_interface(NETWORK_WIFI).connected);
    CHECK(wifi_set_on(d, true) == OK);
    join_ours(d);
}

void kernel_main(void)
{
    if (!read_network()) {
        log_info("test", "SKIPPED: there is no bringup/wifi/network.txt");
        test_end();
    }
    network_test_begin();
    events_register(&wifi_events.common);
    size_t at_start = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    drivers_start(list);
    Device *d = wait_device();

    if (strcmp(test_argument, "restart") == 0) {
        test_restarts(at_start);
    } else if (strcmp(test_argument, "dead") == 0) {
        test_dead(d);
    } else if (strcmp(test_argument, "join") == 0) {
        CHECK(wifi_set_on(d, true) == OK);
        test_refused(d);
    } else if (strcmp(test_argument, "use") == 0) {
        CHECK(wifi_set_on(d, true) == OK);
        join_ours(d);
        test_use(d);
    } else {
        test_off(d);
        test_search(d);
    }
    drivers_stop();
    CHECK(!atomic_load(&wifi) && atomic_load(&wrong) == 0);
    test_end();
}

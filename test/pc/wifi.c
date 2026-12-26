/* The emulator's invented Wi-Fi, through wifi.h, and what it does to the network's wifi
 * interface. The test's thread is the module of both. */
#include "devices/wifi.h"

#include <stdlib.h>

#include "devices/network.h"
#include "log.h"
#include "pc.h"
#include "test.h"

#define WAIT_MS 5000
#define MORE_THAN_A_JOIN_MS 700

/* What came from the driver. `lock` covers it: the events come from the driver's thread. */
typedef struct {
    int nearby, ended, joined, dropped;
    Error error;                    /* of the last joined event */
    bool connected_at_joined_event; /* the interface, then */
    uint64_t ended_us;
    WifiNetwork found[3]; /* the last one of each name, in the table's order */
    int times[3];         /* how often each was found */
} Seen;

static const char *const names[3] = { "Hearts", "Cafe", "Neighbor" };
static const int signals[3] = { -45, -65, -85 };

static Lock events_lock;
static Seen seen;
static Device *current, *network;
static int removed;

static bool wifi_interface_connected(void)
{
    NetworkInterface list[2];
    unsigned count = 0;

    CHECK(network_interfaces(network, list, 2, &count) == OK && count == 2);
    CHECK(strcmp(list[NETWORK_WIFI].name, "wifi") == 0);
    return list[NETWORK_WIFI].connected;
}

/* ---- The module of Wi-Fi ---- */

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    CHECK(d == current);
    current = NULL;
    removed++;
}

static void nearby_event(Device *d, const WifiNetwork *found)
{
    (void)d;
    lock(&events_lock);
    seen.nearby++;
    for (int i = 0; i < 3; i++)
        if (strcmp(found->name, names[i]) == 0) {
            seen.found[i] = *found;
            seen.times[i]++;
        }
    unlock(&events_lock);
}

static void search_ended_event(Device *d)
{
    (void)d;
    lock(&events_lock);
    seen.ended++;
    seen.ended_us = time_now_us();
    unlock(&events_lock);
}

static void joined_event(Device *d, Error error)
{
    /* A real module wouldn't call a driver here. This one only takes the network's lock. */
    bool connected = wifi_interface_connected();

    (void)d;
    lock(&events_lock);
    seen.joined++;
    seen.error = error;
    seen.connected_at_joined_event = connected;
    unlock(&events_lock);
}

static void dropped_event(Device *d)
{
    (void)d;
    lock(&events_lock);
    seen.dropped++;
    unlock(&events_lock);
}

static WifiEvents events = {
    .common = { DEVICE_WIFI, added_event, removed_event },
    .nearby_event = nearby_event,
    .search_ended_event = search_ended_event,
    .joined_event = joined_event,
    .dropped_event = dropped_event,
};

/* ---- The module of the network ---- */

static void network_added_event(Device *d)
{
    network = d;
}

static void network_removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    network = NULL;
}

static void interfaces_changed_event(Device *d)
{
    (void)d;
}

static NetworkEvents network_events = {
    .common = { DEVICE_NETWORK, network_added_event, network_removed_event },
    .interfaces_changed_event = interfaces_changed_event,
};

/* ---- Helpers ---- */

static Seen now_seen(void)
{
    lock(&events_lock);
    Seen s = seen;
    unlock(&events_lock);
    return s;
}

static void forget(void)
{
    lock(&events_lock);
    seen = (Seen){ 0 };
    unlock(&events_lock);
}

static void sleep_ms(uint32_t ms)
{
    uint64_t end_us = time_now_us() + (uint64_t)ms * 1000;

    while (time_now_us() < end_us)
        thread_sleep(10);
}

/* Waits for the one joined event of a join, and gives its error. */
static Error wait_joined(void)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (now_seen().joined == 0 && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(now_seen().joined == 1);
    return now_seen().error;
}

static Error join(const char *name, const char *password)
{
    forget();
    CHECK(wifi_join(current, name, password) == OK);
    CHECK(now_seen().joined == 0);
    return wait_joined();
}

/* The interface connects just after the joined event. */
static bool gets_connected(void)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (!wifi_interface_connected() && time_now_us() < end_us)
        thread_sleep(10);
    return wifi_interface_connected();
}

static void join_hearts(void)
{
    CHECK(join("Hearts", "twoofhearts") == OK);
    CHECK(gets_connected());
}

static void wait_search_end(void)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (now_seen().ended == 0 && time_now_us() < end_us)
        thread_sleep(10);
    CHECK(now_seen().ended == 1);
}

static bool in_log(const char *text)
{
    static char log[64 * 1024 + 1];

    log[log_read(log, sizeof log - 1)] = '\0';
    return strstr(log, text) != NULL;
}

static bool is_near(int signal, int expected)
{
    return signal >= expected - 3 && signal <= expected + 3;
}

/* ---- The tests ---- */

static void test_off(void)
{
    int signal;

    CHECK(strcmp(current->name, "PC Wi-Fi") == 0);
    CHECK(wifi_search(current, 1) == ERROR_BAD_REQUEST);
    CHECK(wifi_stop_search(current) == ERROR_BAD_REQUEST);
    CHECK(wifi_join(current, "Cafe", NULL) == ERROR_BAD_REQUEST);
    CHECK(wifi_leave(current) == ERROR_BAD_REQUEST);
    CHECK(wifi_signal(current, &signal) == ERROR_BAD_REQUEST);
    CHECK(wifi_set_on(current, false) == OK);
}

static void test_country(void)
{
    CHECK(wifi_set_country(current, "BR") == OK);
    CHECK(wifi_set_country(current, "br") == ERROR_BAD_REQUEST);
    CHECK(wifi_set_country(current, "BRA") == ERROR_BAD_REQUEST);
    CHECK(wifi_set_country(current, "B") == ERROR_BAD_REQUEST);
    CHECK(wifi_set_on(current, true) == OK);
    CHECK(wifi_set_on(current, true) == OK);
    CHECK(wifi_set_country(current, "BR") == ERROR_BAD_REQUEST);
}

static void test_search(void)
{
    forget();
    uint64_t start_us = time_now_us();
    CHECK(wifi_search(current, 1) == OK);
    CHECK(wifi_search(current, 1) == ERROR_BAD_REQUEST);
    CHECK(wifi_search(current, 0) == ERROR_BAD_REQUEST);
    wait_search_end();

    Seen s = now_seen();
    CHECK(s.ended_us - start_us >= 1000000);
    CHECK(s.nearby == 3);
    for (int i = 0; i < 3; i++) {
        CHECK(s.times[i] == 1 && is_near(s.found[i].signal, signals[i]));
        CHECK(s.found[i].needs_password == (i != 1));
    }

    /* All of them again every second. */
    forget();
    CHECK(wifi_search(current, 2) == OK);
    wait_search_end();
    CHECK(now_seen().nearby == 6);
    CHECK(wifi_search(current, 0) == ERROR_BAD_REQUEST);

    forget();
    CHECK(wifi_search(current, 1) == OK);
    CHECK(wifi_stop_search(current) == OK);
    int found = now_seen().nearby;
    sleep_ms(1200);
    CHECK(now_seen().nearby == found && now_seen().ended == 0);
    CHECK(wifi_stop_search(current) == OK);
}

static void test_joining(void)
{
    static const char long_name[] = "123456789012345678901234567890123"; /* 33 */

    CHECK(wifi_join(current, "", NULL) == ERROR_BAD_REQUEST);
    CHECK(wifi_join(current, long_name, NULL) == ERROR_BAD_REQUEST);
    CHECK(join(long_name + 1, NULL) == ERROR_WIFI_NOT_IN_RANGE); /* 32 */

    CHECK(join("Hearts", "wrong") == ERROR_WIFI_WRONG_PASSWORD);
    CHECK(join("Hearts", NULL) == ERROR_WIFI_WRONG_PASSWORD);
    CHECK(join("Neighbor", "twoofhearts") == ERROR_WIFI_WRONG_PASSWORD);
    CHECK(join("Neighbor", NULL) == ERROR_WIFI_WRONG_PASSWORD);
    CHECK(join("Nowhere", "twoofhearts") == ERROR_WIFI_NOT_IN_RANGE);
    CHECK(!wifi_interface_connected());
    CHECK(join("Cafe", "ignored") == OK);
    CHECK(gets_connected());
    CHECK(join("Cafe", NULL) == OK);
    CHECK(!now_seen().connected_at_joined_event);
    CHECK(gets_connected());

    uint64_t start_us = time_now_us();
    join_hearts();
    CHECK(time_now_us() - start_us >= 500000);
    CHECK(!now_seen().connected_at_joined_event);

    int signal;
    CHECK(wifi_signal(current, &signal) == OK && is_near(signal, -45));
}

static void test_leaving(void)
{
    int signal;

    forget();
    CHECK(wifi_leave(current) == OK);
    CHECK(!wifi_interface_connected());
    CHECK(wifi_signal(current, &signal) == ERROR_BAD_REQUEST);
    CHECK(wifi_leave(current) == OK);

    join_hearts();
    CHECK(wifi_set_on(current, false) == OK);
    CHECK(!wifi_interface_connected());
    CHECK(wifi_set_on(current, true) == OK);
    CHECK(now_seen().dropped == 0);

    join_hearts();
    wifi_drop();
    CHECK(!wifi_interface_connected());
    wifi_drop();
    CHECK(now_seen().dropped == 1);
    CHECK(wifi_signal(current, &signal) == ERROR_BAD_REQUEST);
}

static void test_replaced_joins(void)
{
    int signal;

    /* Another one while joined: left at once, without a dropped event. */
    join_hearts();
    forget();
    CHECK(wifi_join(current, "Neighbor", "x") == OK);
    CHECK(!wifi_interface_connected());
    CHECK(wifi_signal(current, &signal) == ERROR_BAD_REQUEST);
    CHECK(wait_joined() == ERROR_WIFI_WRONG_PASSWORD);
    CHECK(now_seen().dropped == 0);

    forget();
    CHECK(wifi_join(current, "Nowhere", NULL) == OK);
    CHECK(wifi_join(current, "Cafe", NULL) == OK);
    CHECK(wait_joined() == OK);
    sleep_ms(MORE_THAN_A_JOIN_MS);
    CHECK(now_seen().joined == 1);

    forget();
    CHECK(wifi_join(current, "Cafe", NULL) == OK);
    CHECK(wifi_leave(current) == OK);
    sleep_ms(MORE_THAN_A_JOIN_MS);
    CHECK(now_seen().joined == 0 && !wifi_interface_connected());

    /* A search goes on while joining and joined. */
    forget();
    CHECK(wifi_search(current, 1) == OK);
    CHECK(wifi_join(current, "Cafe", NULL) == OK);
    wait_search_end();
    CHECK(now_seen().joined == 1 && now_seen().nearby == 3);

    forget();
    CHECK(wifi_search(current, 1) == OK);
    CHECK(wifi_join(current, "Cafe", NULL) == OK);
    CHECK(wifi_set_on(current, false) == OK);
    int found = now_seen().nearby;
    sleep_ms(1200);
    Seen s = now_seen();
    CHECK(s.nearby == found && s.ended == 0 && s.joined == 0 && s.dropped == 0);
    CHECK(wifi_set_on(current, true) == OK);
}

static void test_restart(void)
{
    join_hearts();
    CHECK(wifi_search(current, 5) == OK);
    CHECK(driver_restart(&wifi_driver.common) == OK && current && removed == 1);
    forget();
    CHECK(!wifi_interface_connected());
    CHECK(wifi_leave(current) == ERROR_BAD_REQUEST);
    CHECK(wifi_set_country(current, "BR") == OK);
    CHECK(wifi_set_on(current, true) == OK);
    join_hearts();
    CHECK(wifi_search(current, 1) == OK);
    wait_search_end();
    CHECK(now_seen().nearby == 3 && now_seen().dropped == 0);
}

static void test_log(void)
{
    CHECK(in_log("wifi: joined Hearts") && in_log("wifi: left Hearts"));
    CHECK(in_log("wifi: Hearts dropped"));
    CHECK(!in_log("twoofhearts"));
}

void kernel_main(void)
{
    lock_init(&events_lock);
    events_register(&events.common);
    events_register(&network_events.common);
    network_init(8000);
    wifi_init();
    drivers_start(platform_drivers);

    test_off();
    test_country();
    test_search();
    test_joining();
    test_leaving();
    test_replaced_joins();
    test_restart();
    test_log();
    drivers_stop();
    CHECK(!current);
    test_end();
}

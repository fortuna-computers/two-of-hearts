/* The emulator's names, ping, interfaces and cable, through network.h. It passes without a
 * network. "Outside" is the PC's own address: what needs it is skipped on a PC without one. */
#include "devices/network.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "part.h"
#include "pc.h"
#include "test.h"

#define WAIT_MS 5000
#define SEARCHES 8

/* What came for one owner. */
typedef struct {
    int found, named, ping, connected, visitor, data, failed;
    Error error; /* of the last found, named, ping or failed event */
    NetworkAddress first;
    unsigned count;
    bool closed; /* from here on, no event may come */
} Events;

static Lock events_lock; /* covers every Events and changed */
static Thread *test_thread;
static Device *current;
static int changed;

#define NOTE(owner, statement)        \
    do {                              \
        Events *e = (owner);          \
        lock(&events_lock);           \
        CHECK(!e->closed);            \
        statement;                    \
        unlock(&events_lock);         \
        thread_wake(test_thread);     \
    } while (0)

static void added_event(Device *d)
{
    current = d;
}

static void removed_event(Device *d, bool restarting)
{
    (void)d;
    (void)restarting;
    current = NULL;
}

static void address_found_event(Device *d, void *owner, Error error, const NetworkAddress *list,
                                unsigned count)
{
    (void)d;
    NOTE(owner, (e->found++, e->error = error, e->count = count,
                 e->first = count ? list[0] : (NetworkAddress){ 0 }));
}

static void name_found_event(Device *d, void *owner, Error error, const char *name)
{
    (void)d;
    CHECK((error == OK) == (name != NULL));
    NOTE(owner, (e->named++, e->error = error));
}

static void ping_event(Device *d, void *owner, Error error, uint32_t microseconds)
{
    (void)d;
    CHECK(microseconds < WAIT_MS * 1000);
    NOTE(owner, (e->ping++, e->error = error));
}

static void connected_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->connected++);
}

static void visitor_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->visitor++);
}

static void data_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->data++);
}

static void failed_event(Device *d, void *owner, Error error)
{
    (void)d;
    NOTE(owner, (e->failed++, e->error = error));
}

static void interfaces_changed_event(Device *d)
{
    (void)d;
    lock(&events_lock);
    changed++;
    unlock(&events_lock);
    thread_wake(test_thread);
}

static NetworkEvents events = {
    .common = { "network", added_event, removed_event },
    .address_found_event = address_found_event,
    .name_found_event = name_found_event,
    .ping_event = ping_event,
    .connected_event = connected_event,
    .visitor_event = visitor_event,
    .data_event = data_event,
    .failed_event = failed_event,
    .interfaces_changed_event = interfaces_changed_event,
};

static int count(const int *counter)
{
    lock(&events_lock);
    int value = *counter;
    unlock(&events_lock);
    return value;
}

/* Waits until the counter has passed `seen`. False, and a failed check, if it never does. */
static bool wait_past(const int *counter, int seen)
{
    uint64_t end_us = time_now_us() + WAIT_MS * 1000;

    while (count(counter) <= seen) {
        if (time_now_us() >= end_us) {
            CHECK(!"the event came");
            return false;
        }
        thread_sleep(10);
    }
    return true;
}

static void forget(Events *owner)
{
    lock(&events_lock);
    owner->closed = true;
    unlock(&events_lock);
}

static NetworkAddress address(const char *text, uint16_t port)
{
    NetworkAddress a = { .port = port };

    CHECK(inet_pton(AF_INET, text, a.bytes) == 1);
    return a;
}

static void close_it(NetworkConnection *c, Events *owner)
{
    CHECK(network_close(current, c) == OK);
    forget(owner);
}

/* ---- Names ---- */

/* Searches for a name and waits for the answer, which it returns. */
static Error find(const char *name, Events *owner)
{
    CHECK(network_find_address(current, name, owner) == OK);
    wait_past(&owner->found, 0);
    lock(&events_lock);
    Error e = owner->error;
    unlock(&events_lock);
    return e;
}

static void test_names(void)
{
    static Events localhost, plain, other, missing, name;
    static char long_name[255];

    CHECK(find("localhost", &localhost) == OK);
    CHECK(localhost.count >= 1 && localhost.first.bytes[0] == 127 && localhost.first.port == 0);
    CHECK(find("127.0.0.1", &plain) == OK && plain.count == 1 && plain.first.bytes[0] == 127);
    CHECK(find("10.0.0.1", &other) == OK && other.count == 1 && other.first.bytes[0] == 10 &&
          other.first.bytes[3] == 1);
    Error e = find("no-such-name.invalid", &missing);
    CHECK(e == ERROR_NETWORK_NOT_FOUND || e == ERROR_NETWORK_UNREACHABLE);
    CHECK(missing.count == 0);

    CHECK(network_find_address(current, "", &missing) == ERROR_BAD_REQUEST);
    memset(long_name, 'a', 254);
    CHECK(network_find_address(current, long_name, &missing) == ERROR_BAD_REQUEST);

    NetworkAddress a = address("127.0.0.1", 0);
    CHECK(network_find_name(current, &a, &name) == OK);
    wait_past(&name.named, 0);
    a.v6 = true;
    CHECK(network_find_name(current, &a, &name) == ERROR_NOT_SUPPORTED);
    thread_sleep(50);
    CHECK(count(&name.named) == 1 && count(&localhost.found) == 1);
}

/* Starts a search, also when those given up still run. */
static void find_when_room(const char *name, Events *owner)
{
    uint64_t end_us = time_now_us() + 15 * 1000000;
    Error e;

    while ((e = network_find_address(current, name, owner)) == ERROR_NO_MEMORY &&
           time_now_us() < end_us)
        thread_sleep(10);
    CHECK(e == OK);
}

static void test_give_up(void)
{
    static Events given_up[SEARCHES], extra[100], after, restarted[3], last;
    char name[32];

    int started = 0;
    for (; started < SEARCHES; started++) {
        snprintf(name, sizeof name, "one%d.invalid", started);
        CHECK(network_find_address(current, name, &given_up[started]) == OK);
    }
    /* A quick answer may have made room again, so this is tried several times. */
    bool full = false;
    int extras = 0;
    for (; extras < 100 && !full; extras++) {
        snprintf(name, sizeof name, "extra%d.invalid", extras);
        full = network_find_address(current, name, &extra[extras]) == ERROR_NO_MEMORY;
    }
    if (!full)
        printf("skipped: the searches ended too fast to run out of room\n");

    uint64_t begin_us = time_now_us();
    for (int i = 0; i < SEARCHES; i++)
        CHECK(network_cancel(current, &given_up[i]) == OK);
    for (int i = 0; i < extras; i++)
        CHECK(network_cancel(current, &extra[i]) == OK);
    CHECK(time_now_us() - begin_us < 100000);
    for (int i = 0; i < SEARCHES; i++)
        forget(&given_up[i]);
    for (int i = 0; i < extras; i++)
        forget(&extra[i]);
    thread_sleep(1000);
    find_when_room("localhost", &after);
    wait_past(&after.found, 0);

    for (int i = 0; i < 3; i++) {
        snprintf(name, sizeof name, "two%d.invalid", i);
        find_when_room(name, &restarted[i]);
    }
    CHECK(driver_restart(&network_driver.common) == OK);
    for (int i = 0; i < 3; i++)
        forget(&restarted[i]);
    find_when_room("localhost", &last);
    wait_past(&last.found, 0);
    CHECK(network_cancel(current, &last) == OK);
}

/* ---- Ping ---- */

static bool pings_allowed = true;

static void test_ping(void)
{
    static Events o[3], cancelled, never;
    static const unsigned sizes[] = { 0, 56, 1472 };
    NetworkAddress to = address("127.0.0.1", 0);

    Error e = network_ping(current, &to, sizes[0], &o[0]);
    if (e == ERROR_NOT_SUPPORTED) {
        pings_allowed = false;
        printf("skipped: this PC doesn't allow pings\n");
        return;
    }
    CHECK(e == OK);
    for (int i = 1; i < 3; i++)
        CHECK(network_ping(current, &to, sizes[i], &o[i]) == OK);
    for (int i = 0; i < 3; i++)
        if (wait_past(&o[i].ping, 0))
            CHECK(o[i].error == OK);
    CHECK(network_ping(current, &to, 1473, &never) == ERROR_BAD_REQUEST);
    CHECK(network_cancel(current, &o[0]) == OK); /* it has ended */
    CHECK(network_cancel(current, &never) == OK);

    CHECK(network_ping(current, &to, 56, &cancelled) == OK);
    CHECK(network_cancel(current, &cancelled) == OK);
    int seen = count(&cancelled.ping); /* the answer may have been faster */
    thread_sleep(50);
    CHECK(count(&cancelled.ping) == seen);
    for (int i = 0; i < 3; i++)
        CHECK(count(&o[i].ping) == 1);
    to.v6 = true;
    CHECK(network_ping(current, &to, 0, &never) == ERROR_NOT_SUPPORTED);
}

/* ---- Interfaces ---- */

static NetworkInterface read_interface(unsigned number)
{
    NetworkInterface list[NETWORK_INTERFACES];
    unsigned n = 0;

    CHECK(network_interfaces(current, list, NETWORK_INTERFACES, &n) == OK && n == 2);
    return list[number];
}

static bool is_zero(const NetworkAddress *a)
{
    return !a->v6 && !a->port && !a->bytes[0] && !a->bytes[1] && !a->bytes[2] && !a->bytes[3];
}

static void change(NetworkInterfaceNumber number, bool connected)
{
    int seen = count(&changed);

    network_set_connected(number, connected);
    wait_past(&changed, seen);
}

static bool name_is(const char *expected)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("network"), "name", &value) && part_value_read(&value, &data) == OK);
    return strcmp(data.text, expected) == 0;
}

/* It is only remembered, until the driver stops. */
static void test_computer_name(void)
{
    CHECK(name_is("") && network_set_name(current, "two-of-hearts") == OK && name_is("two-of-hearts"));
    CHECK(network_set_name(current, "a_b") == ERROR_BAD_REQUEST && name_is("two-of-hearts"));
    CHECK(driver_restart(&network_driver.common) == OK && name_is(""));
}

static void test_interfaces(void)
{
    NetworkInterface list[2], wanted;
    unsigned n = 0;

    memset(list, 0, sizeof list);
    CHECK(network_interfaces(current, list, 1, &n) == OK && n == 2);
    CHECK(strcmp(list[0].name, "ethernet") == 0 && list[1].name[0] == 0);
    NetworkInterface ethernet = read_interface(NETWORK_ETHERNET);
    NetworkInterface wifi = read_interface(NETWORK_WIFI);
    CHECK(ethernet.connected && ethernet.automatic);
    CHECK(strcmp(wifi.name, "wifi") == 0 && !wifi.connected && wifi.automatic);
    CHECK(is_zero(&wifi.address) && is_zero(&wifi.gateway) && is_zero(&wifi.name_server) &&
          wifi.prefix == 0);

    wanted = (NetworkInterface){ .name = "wlan0" };
    CHECK(network_set_interface(current, &wanted) == ERROR_BAD_REQUEST);
    wanted = (NetworkInterface){ .name = "wifi", .prefix = 33 };
    CHECK(network_set_interface(current, &wanted) == ERROR_BAD_REQUEST);
    wanted.prefix = 24;
    wanted.gateway.v6 = true;
    CHECK(network_set_interface(current, &wanted) == ERROR_BAD_REQUEST);

    wanted = (NetworkInterface){ .name = "wifi", .connected = true, .prefix = 24,
                                 .address = address("10.1.2.3", 0),
                                 .gateway = address("10.1.2.1", 0),
                                 .name_server = address("10.1.2.2", 0) };
    int seen = count(&changed);
    CHECK(network_set_interface(current, &wanted) == OK);
    wait_past(&changed, seen);
    wifi = read_interface(NETWORK_WIFI);
    CHECK(!wifi.automatic && !wifi.connected && wifi.prefix == 24);
    CHECK(wifi.address.bytes[3] == 3 && wifi.gateway.bytes[3] == 1 &&
          wifi.name_server.bytes[3] == 2);
    seen = count(&changed);
    CHECK(network_set_interface(current, &wanted) == OK); /* nothing new */
    network_set_connected(NETWORK_ETHERNET, true);
    thread_sleep(50);
    CHECK(count(&changed) == seen);

    wanted = (NetworkInterface){ .name = "wifi", .automatic = true };
    CHECK(network_set_interface(current, &wanted) == OK);
    wait_past(&changed, seen);
    wifi = read_interface(NETWORK_WIFI);
    CHECK(wifi.automatic && is_zero(&wifi.address));

    /* A restart keeps the cables and forgets a fixed address. */
    wanted = (NetworkInterface){ .name = "ethernet", .address = address("10.9.9.9", 0) };
    CHECK(network_set_interface(current, &wanted) == OK);
    change(NETWORK_WIFI, true);
    CHECK(driver_restart(&network_driver.common) == OK);
    ethernet = read_interface(NETWORK_ETHERNET);
    CHECK(ethernet.automatic && ethernet.connected && read_interface(NETWORK_WIFI).connected);
    change(NETWORK_WIFI, false);
}

/* ---- The cable ---- */

/* A connection to this server, both ends. */
static void connect_pair(NetworkConnection *server, Events *server_owner, const char *host,
                         uint16_t port, NetworkConnection **a, Events *a_owner,
                         NetworkConnection **b, Events *b_owner)
{
    NetworkAddress to = address(host, port), from;
    Error e;

    CHECK(network_connect(current, NULL, &to, a_owner, a) == OK);
    for (;;) {
        int seen = count(&server_owner->visitor);

        e = network_accept(current, server, b_owner, b, &from);
        if (e != ERROR_NETWORK_TRY_LATER || !wait_past(&server_owner->visitor, seen))
            break;
    }
    CHECK(e == OK && wait_past(&a_owner->connected, 0));
}

/* A socket of Linux's to the port, sending one message if it is UDP. */
static int plain_socket(int type, const char *host, uint16_t port)
{
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(port) };
    int fd = socket(AF_INET, type, 0);

    CHECK(inet_pton(AF_INET, host, &to.sin_addr) == 1);
    CHECK(connect(fd, (struct sockaddr *)&to, sizeof to) == 0);
    if (type == SOCK_DGRAM)
        CHECK(send(fd, "hi", 2, 0) == 2);
    return fd;
}

static void send_and_receive(NetworkConnection *from, NetworkConnection *to, Events *to_owner)
{
    char byte = 0;
    size_t n;
    Error e;

    CHECK(network_send(current, from, "7", 1, &n) == OK && n == 1);
    for (;;) {
        int seen = count(&to_owner->data);

        e = network_receive(current, to, &byte, 1, &n);
        if (e != ERROR_NETWORK_TRY_LATER || !wait_past(&to_owner->data, seen))
            break;
    }
    CHECK(e == OK && byte == '7');
}

static void test_cable_offline_names(void)
{
    static Events localhost, other, numbers, name;
    NetworkAddress a = address("10.0.0.1", 0);

    change(NETWORK_ETHERNET, false);
    CHECK(find("localhost", &localhost) == OK);
    CHECK(find("10.0.0.1", &numbers) == OK);
    CHECK(find("no-such-name.invalid", &other) == ERROR_NETWORK_UNREACHABLE);
    CHECK(network_find_name(current, &a, &name) == OK);
    if (wait_past(&name.named, 0))
        CHECK(name.error == ERROR_NETWORK_UNREACHABLE);
    change(NETWORK_ETHERNET, true);
}

static void test_cable(const char *outside)
{
    static Events s, u, near_a, near_b, far_a, far_b, new_one, ping_out, connecting, again_a,
        again_b;
    NetworkConnection *server, *udp, *na, *nb, *fa, *fb, *c, *pending = NULL;
    NetworkAddress to, from, own;
    char buf[8];
    size_t n;

    CHECK(network_serve(current, &(NetworkAddress){ 0 }, &s, &server) == OK);
    CHECK(network_local_address(current, server, &own) == OK);
    uint16_t port = own.port;
    CHECK(network_open_udp(current, &(NetworkAddress){ 0 }, &u, &udp) == OK);
    CHECK(network_local_address(current, udp, &own) == OK);
    uint16_t udp_port = own.port;
    connect_pair(server, &s, "127.0.0.1", port, &na, &near_a, &nb, &near_b);
    connect_pair(server, &s, outside, port, &fa, &far_a, &fb, &far_b);

    /* Still on their way when the cable is pulled, to an address where nobody is. */
    to = address("192.0.2.1", 80);
    if (network_connect(current, NULL, &to, &connecting, &pending) != OK)
        pending = NULL;
    bool pinging = pings_allowed && network_ping(current, &to, 8, &ping_out) == OK;

    /* Wi-Fi in: pulling the cable changes nothing. */
    change(NETWORK_WIFI, true);
    change(NETWORK_ETHERNET, false);
    send_and_receive(fa, fb, &far_b);
    CHECK(count(&far_a.failed) == 0 && count(&far_b.failed) == 0);
    change(NETWORK_WIFI, false);

    if (wait_past(&far_a.failed, 0))
        CHECK(far_a.error == ERROR_NETWORK_CONNECTION_LOST);
    if (wait_past(&far_b.failed, 0))
        CHECK(far_b.error == ERROR_NETWORK_CONNECTION_LOST);
    if (pending && wait_past(&connecting.failed, 0))
        CHECK(connecting.error == ERROR_NETWORK_UNREACHABLE);
    if (pinging && wait_past(&ping_out.ping, 0))
        CHECK(ping_out.error == ERROR_NETWORK_UNREACHABLE);
    CHECK(network_send(current, fa, "x", 1, &n) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_receive(current, fa, buf, sizeof buf, &n) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_local_address(current, fa, &own) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_set_option(current, fa, NETWORK_NO_DELAY, 1) ==
          ERROR_NETWORK_CONNECTION_LOST);
    send_and_receive(na, nb, &near_b);

    to = address(outside, port);
    CHECK(network_connect(current, NULL, &to, &new_one, &c) == ERROR_NETWORK_UNREACHABLE);
    if (pings_allowed)
        CHECK(network_ping(current, &to, 0, &new_one) == ERROR_NETWORK_UNREACHABLE);
    to.port = udp_port;
    CHECK(network_send_to(current, udp, &to, "x", 1) == ERROR_NETWORK_UNREACHABLE);

    /* A visitor and a message from outside are thrown away; this PC's own arrive. */
    int seen = count(&s.visitor);
    int visitor = plain_socket(SOCK_STREAM, outside, port);
    CHECK(wait_past(&s.visitor, seen));
    CHECK(network_accept(current, server, &new_one, &c, &from) == ERROR_NETWORK_TRY_LATER);
    CHECK(recv(visitor, buf, sizeof buf, 0) <= 0);
    close(visitor);
    int lost = plain_socket(SOCK_DGRAM, outside, udp_port);
    thread_sleep(50);
    CHECK(network_receive_from(current, udp, &from, buf, sizeof buf, &n) ==
          ERROR_NETWORK_TRY_LATER);
    int near = plain_socket(SOCK_DGRAM, "127.0.0.1", udp_port);
    CHECK(wait_past(&u.data, 0));
    CHECK(network_receive_from(current, udp, &from, buf, sizeof buf, &n) == OK && n == 2 &&
          from.bytes[0] == 127);
    close(near);
    close(lost);

    change(NETWORK_ETHERNET, true);
    CHECK(network_receive_from(current, udp, &from, buf, sizeof buf, &n) ==
          ERROR_NETWORK_TRY_LATER);
    CHECK(count(&far_a.failed) == 1 && count(&far_b.failed) == 1);
    CHECK(count(&near_a.failed) == 0 && count(&near_b.failed) == 0);
    close_it(fa, &far_a);
    close_it(fb, &far_b);
    if (pending)
        close_it(pending, &connecting);

    /* The same server answers again. A cable put back at once still breaks what it carried. */
    connect_pair(server, &s, outside, port, &fa, &again_a, &fb, &again_b);
    send_and_receive(fa, fb, &again_b);
    network_set_connected(NETWORK_ETHERNET, false);
    network_set_connected(NETWORK_ETHERNET, true);
    wait_past(&again_a.failed, 0);
    wait_past(&again_b.failed, 0);
    close_it(fa, &again_a);
    close_it(fb, &again_b);
    close_it(na, &near_a);
    close_it(nb, &near_b);
    close_it(server, &s);
    close_it(udp, &u);
}

void kernel_main(void)
{
    uint16_t random;
    char outside[INET_ADDRSTRLEN];

    test_thread = thread_self();
    lock_init(&events_lock);
    random_bytes(&random, sizeof random);
    network_init(10000 + random % 20000);
    events_register(&events.common);
    drivers_start(platform_drivers);
    if (!current) {
        CHECK(!"the network is there");
        test_end();
    }

    test_names();
    test_give_up();
    test_ping();
    test_computer_name();
    test_interfaces();
    test_cable_offline_names();
    NetworkInterface ethernet = read_interface(NETWORK_ETHERNET);
    if (is_zero(&ethernet.address))
        printf("skipped: the cable, since this PC has no address\n");
    else if (inet_ntop(AF_INET, ethernet.address.bytes, outside, sizeof outside))
        test_cable(outside);
    drivers_stop();
    CHECK(!current);
    test_end();
}

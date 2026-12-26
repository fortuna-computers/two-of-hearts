/* The emulator's network, through network.h. Only on 127.0.0.1, so it works without a network.
 * The other side is the driver itself, or Linux's sockets. */
#include "devices/network.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#include "pc.h"
#include "test.h"

#define BIG (1024 * 1024)
#define WAIT_MS 5000

/* What came for one connection. Its address is the connection's owner. */
typedef struct {
    int connected, visitor, data, room, failed;
    int connected_before_data; /* data events that came before the connected one */
    Error error;               /* of the last failed_event */
    bool closed;               /* from here on, no event may come */
} Events;

static Lock events_lock; /* covers every Events */
static Thread *test_thread;
static Device *current;
static int removed;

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
    (void)restarting;
    CHECK(d == current);
    current = NULL;
    removed++;
}

static void connected_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, (e->connected++, e->connected_before_data = e->data));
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

static void room_event(Device *d, void *owner)
{
    (void)d;
    NOTE(owner, e->room++);
}

static void failed_event(Device *d, void *owner, Error error)
{
    (void)d;
    NOTE(owner, (e->failed++, e->error = error));
}

static NetworkEvents events = {
    .common = { DEVICE_NETWORK, added_event, removed_event },
    .connected_event = connected_event,
    .visitor_event = visitor_event,
    .data_event = data_event,
    .room_event = room_event,
    .failed_event = failed_event,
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

/* ---- Helpers, with the loops of doc/internals/drivers.md ---- */

static NetworkAddress local(uint16_t port)
{
    return (NetworkAddress){ .bytes = { 127, 0, 0, 1 }, .port = port };
}

static uint16_t port_of(NetworkConnection *c)
{
    NetworkAddress a;

    CHECK(network_local_address(current, c, &a) == OK);
    return a.port;
}

static void close_it(NetworkConnection *c, Events *owner)
{
    CHECK(network_close(current, c) == OK);
    lock(&events_lock);
    owner->closed = true;
    unlock(&events_lock);
}

/* A server on a free port. */
static NetworkConnection *serve_any(Events *owner, uint16_t *port)
{
    NetworkConnection *server = NULL;

    CHECK(network_serve(current, 0, owner, &server) == OK);
    *port = port_of(server);
    return server;
}

static NetworkConnection *accept_one(NetworkConnection *server, Events *server_owner,
                                     Events *owner, NetworkAddress *from)
{
    NetworkConnection *c = NULL;
    Error e;

    for (;;) {
        int seen = count(&server_owner->visitor);

        e = network_accept(current, server, owner, &c, from);
        if (e != ERROR_NETWORK_TRY_LATER || !wait_past(&server_owner->visitor, seen))
            break;
    }
    CHECK(e == OK);
    return c;
}

/* Both ends of a new connection. */
static bool connect_pair(NetworkConnection *server, uint16_t port, Events *server_owner,
                         NetworkConnection **a, Events *a_owner, NetworkConnection **b,
                         Events *b_owner)
{
    NetworkAddress to = local(port), from;

    CHECK(network_connect(current, &to, a_owner, a) == OK);
    *b = accept_one(server, server_owner, b_owner, &from);
    return *b && wait_past(&a_owner->connected, 0);
}

/* Receives at least one byte, or the end (0). */
static Error receive_some(NetworkConnection *c, Events *owner, void *to, size_t size, size_t *got)
{
    for (;;) {
        int seen = count(&owner->data);
        Error e = network_receive(current, c, to, size, got);

        if (e != ERROR_NETWORK_TRY_LATER)
            return e;
        if (!wait_past(&owner->data, seen))
            return e;
    }
}

static uint8_t pattern(size_t i, unsigned seed)
{
    return (uint8_t)(i * 13 + i / 4096 + seed);
}

/* ---- TCP ---- */

static void test_both_ways(void)
{
    static Events s, a, b;
    static uint8_t out[2][BIG], in[2][BIG], buf[4096];
    NetworkConnection *server, *c[2];
    size_t sent[2] = { 0 }, received[2] = { 0 }, got;
    uint16_t port;

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &c[0], &a, &c[1], &b))
        return;
    CHECK(count(&a.connected) == 1 && count(&a.connected_before_data) == 0);
    for (int side = 0; side < 2; side++)
        for (size_t i = 0; i < BIG; i++)
            out[side][i] = pattern(i, (unsigned)side);

    /* Each side sends and receives what it can, until both have everything. */
    uint64_t end_us = time_now_us() + 20 * 1000000;
    while ((received[0] < BIG || received[1] < BIG) && time_now_us() < end_us) {
        bool moved = false;

        for (int side = 0; side < 2; side++) {
            size_t n;

            if (sent[side] < BIG) {
                Error e = network_send(current, c[side], out[side] + sent[side],
                                       BIG - sent[side], &n);
                CHECK(e == OK || e == ERROR_NETWORK_TRY_LATER);
                if (e == OK) {
                    sent[side] += n;
                    moved = true;
                }
            }
            size_t *at = &received[1 - side];
            Error e = network_receive(current, c[side], in[1 - side] + *at, BIG - *at, &n);
            CHECK(e == OK || e == ERROR_NETWORK_TRY_LATER);
            if (e == OK) {
                *at += n;
                moved = true;
            }
        }
        if (!moved)
            thread_sleep(10);
    }
    CHECK(memcmp(in[0], out[0], BIG) == 0 && memcmp(in[1], out[1], BIG) == 0);

    CHECK(network_end_sending(current, c[0]) == OK);
    CHECK(network_end_sending(current, c[0]) == OK);
    CHECK(network_send(current, c[0], "x", 1, &got) == ERROR_BAD_REQUEST);
    CHECK(receive_some(c[1], &b, buf, sizeof buf, &got) == OK && got == 0);
    CHECK(network_send(current, c[1], "still", 5, &got) == OK && got == 5);
    CHECK(receive_some(c[0], &a, buf, sizeof buf, &got) == OK && got == 5 &&
          memcmp(buf, "still", 5) == 0);
    CHECK(network_end_sending(current, c[1]) == OK);
    CHECK(receive_some(c[0], &a, buf, sizeof buf, &got) == OK && got == 0);
    CHECK(network_receive(current, c[0], buf, 0, &got) == OK && got == 0);
    CHECK(count(&a.failed) == 0 && count(&b.failed) == 0);

    close_it(c[0], &a);
    close_it(c[1], &b);
    close_it(server, &s);
}

/* Sends until there is no more room. Returns how much that was. */
static size_t fill_up(NetworkConnection *c)
{
    static const uint8_t buf[65536];
    size_t total = 0, sent;
    Error e;

    while ((e = network_send(current, c, buf, sizeof buf, &sent)) == OK && total < 256 * BIG)
        total += sent;
    CHECK(e == ERROR_NETWORK_TRY_LATER);
    return total;
}

static void test_full(void)
{
    static Events s, a, b;
    static uint8_t buf[65536];
    NetworkConnection *server, *from, *to;
    uint16_t port;
    size_t got, received = 0;

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &from, &a, &to, &b))
        return;
    size_t total = fill_up(from);
    int seen = count(&a.room);
    while (received < total) {
        if (receive_some(to, &b, buf, sizeof buf, &got) != OK || got == 0)
            break;
        received += got;
    }
    CHECK(received == total);
    CHECK(wait_past(&a.room, seen));
    CHECK(network_send(current, from, buf, 1, &got) == OK && got == 1);
    close_it(from, &a);
    close_it(to, &b);
    close_it(server, &s);
}

/* A socket of Linux's, connected to a port of this PC. */
static int plain_connect(uint16_t port)
{
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(port),
                              .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    CHECK(connect(fd, (struct sockaddr *)&to, sizeof to) == 0);
    return fd;
}

static void test_refused_and_broken(void)
{
    static Events refused, s, a, b, a2, b2;
    NetworkConnection *server, *c, *other;
    NetworkAddress to;
    uint16_t port;
    uint8_t buf[16];
    size_t n;
    int value;

    /* A port that was just free, and has no server. */
    server = serve_any(&s, &port);
    close_it(server, &s);
    to = local(port);
    CHECK(network_connect(current, &to, &refused, &c) == OK);
    if (wait_past(&refused.failed, 0))
        CHECK(refused.error == ERROR_NETWORK_REFUSED);
    CHECK(network_send(current, c, "x", 1, &n) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_receive(current, c, buf, sizeof buf, &n) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_end_sending(current, c) == ERROR_NETWORK_CONNECTION_LOST);
    close_it(c, &refused);
    CHECK(count(&refused.failed) == 1 && refused.connected == 0);

    /* A server that closes with an error: a reset. First the event, then the send. */
    for (int send_first = 0; send_first < 2; send_first++) {
        static Events client_events[2];
        Events *co = &client_events[send_first];
        int listener = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in address = { .sin_family = AF_INET,
                                       .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
        socklen_t size = sizeof address;
        const struct linger reset = { .l_onoff = 1, .l_linger = 0 };

        CHECK(bind(listener, (struct sockaddr *)&address, size) == 0 && listen(listener, 1) == 0);
        CHECK(getsockname(listener, (struct sockaddr *)&address, &size) == 0);
        to = local(ntohs(address.sin_port));
        CHECK(network_connect(current, &to, co, &c) == OK);
        int visitor = accept(listener, NULL, NULL);
        CHECK(visitor >= 0 && wait_past(&co->connected, 0));
        CHECK(setsockopt(visitor, SOL_SOCKET, SO_LINGER, &reset, sizeof reset) == 0);
        close(visitor);
        if (send_first) {
            usleep(1000);
            Error e = network_send(current, c, "x", 1, &n);
            CHECK(e == OK || e == ERROR_NETWORK_CONNECTION_LOST);
        }
        if (wait_past(&co->failed, 0))
            CHECK(co->error == ERROR_NETWORK_CONNECTION_LOST);
        CHECK(network_send(current, c, "x", 1, &n) == ERROR_NETWORK_CONNECTION_LOST);
        CHECK(network_receive(current, c, buf, sizeof buf, &n) == ERROR_NETWORK_CONNECTION_LOST);
        thread_sleep(20);
        CHECK(count(&co->failed) == 1);
        close_it(c, co);
        close(listener);
    }

    /* Options. */
    server = serve_any(&a, &port);
    if (!connect_pair(server, port, &a, &c, &b, &other, &a2))
        return;
    for (NetworkOption option = NETWORK_KEEPALIVE; option <= NETWORK_NO_DELAY; option++) {
        CHECK(network_get_option(current, c, option, &value) == OK && value == 0);
        CHECK(network_set_option(current, c, option, 1) == OK);
        CHECK(network_get_option(current, c, option, &value) == OK && value == 1);
        CHECK(network_set_option(current, c, option, 0) == OK);
        CHECK(network_get_option(current, c, option, &value) == OK && value == 0);
        CHECK(network_set_option(current, c, option, 2) == ERROR_BAD_REQUEST);
        CHECK(network_set_option(current, server, option, 1) == ERROR_BAD_REQUEST);
        CHECK(network_get_option(current, server, option, &value) == ERROR_BAD_REQUEST);
    }
    CHECK(network_send(current, server, "x", 1, &n) == ERROR_BAD_REQUEST);
    CHECK(network_receive(current, server, buf, 1, &n) == ERROR_BAD_REQUEST);
    CHECK(network_end_sending(current, server) == ERROR_BAD_REQUEST);
    CHECK(network_accept(current, c, &b2, &other, &to) == ERROR_BAD_REQUEST);
    CHECK(network_send_to(current, c, &to, "x", 1) == ERROR_BAD_REQUEST);
    CHECK(network_receive_from(current, c, &to, buf, 1, &n) == ERROR_BAD_REQUEST);
    close_it(c, &b);
    close_it(other, &a2);
    close_it(server, &a);
}

static void test_close_with_unread_data(void)
{
    static Events s, a, b;
    static uint8_t buf[65536];
    NetworkConnection *server, *from, *to;
    uint16_t port;
    size_t got, received = 0;

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &from, &a, &to, &b))
        return;
    CHECK(network_send(current, to, "unread", 6, &got) == OK);
    CHECK(wait_past(&a.data, 0));
    size_t total = fill_up(from); /* much of it is still to be sent */
    close_it(from, &a);
    for (;;) {
        Error e = receive_some(to, &b, buf, sizeof buf, &got);

        CHECK(e == OK);
        if (e != OK || got == 0)
            break;
        received += got;
    }
    CHECK(received == total);
    close_it(to, &b);
    close_it(server, &s);
}

static void test_ports_and_visitors(void)
{
    static Events s, s2, a, b, visitors[3], accepted[3];
    NetworkConnection *server, *again, *c[3], *d[3], *first, *second;
    NetworkAddress from;
    uint16_t port;

    server = serve_any(&s, &port);
    CHECK(network_serve(current, port, &s2, &again) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(network_accept(current, server, &a, &first, &from) == ERROR_NETWORK_TRY_LATER);

    /* The same port again, right after a server with an open connection was closed. */
    if (!connect_pair(server, port, &s, &first, &a, &second, &b))
        return;
    close_it(second, &b);
    close_it(server, &s);
    CHECK(network_serve(current, port, &s2, &server) == OK);
    close_it(first, &a);

    for (int i = 0; i < 3; i++) {
        NetworkAddress to = local(port);

        CHECK(network_connect(current, &to, &visitors[i], &c[i]) == OK);
    }
    for (int i = 0; i < 3; i++)
        CHECK(wait_past(&visitors[i].connected, 0));
    for (int i = 0; i < 3; i++) {
        d[i] = accept_one(server, &s2, &accepted[i], &from);
        CHECK(from.bytes[0] == 127 && port_of(d[i]) == port);
        int which = from.port == port_of(c[0]) ? 0 : from.port == port_of(c[1]) ? 1 : 2;
        size_t n;
        char byte = '0';

        CHECK(from.port == port_of(c[which]));
        CHECK(network_send(current, c[which], "7", 1, &n) == OK);
        CHECK(receive_some(d[i], &accepted[i], &byte, 1, &n) == OK && byte == '7');
    }
    for (int i = 0; i < 3; i++) {
        close_it(c[i], &visitors[i]);
        close_it(d[i], &accepted[i]);
    }
    close_it(server, &s2);
}

/* Closing while events are on their way: none may come afterwards (close_it). */
static void test_connect_and_close(void)
{
    static Events s, a[200], b[200];
    NetworkConnection *server, *from, *to;
    uint16_t port;
    NetworkAddress address;
    size_t n;

    server = serve_any(&s, &port);
    for (int i = 0; i < 200; i++) {
        NetworkAddress target = local(port);

        CHECK(network_connect(current, &target, &a[i], &from) == OK);
        if (i % 2) {
            to = accept_one(server, &s, &b[i], &address);
            network_send(current, to, "data", 4, &n);
            close_it(from, &a[i]);
            network_send(current, to, "more", 4, &n);
            close_it(to, &b[i]);
        } else {
            close_it(from, &a[i]);
            while (network_accept(current, server, &b[i], &to, &address) == OK)
                close_it(to, &b[i]);
        }
    }
    close_it(server, &s);
}

/* ---- UDP ---- */

static Error receive_message(NetworkConnection *c, Events *owner, NetworkAddress *from, void *to,
                             size_t size, size_t *got)
{
    for (;;) {
        int seen = count(&owner->data);
        Error e = network_receive_from(current, c, from, to, size, got);

        if (e != ERROR_NETWORK_TRY_LATER || !wait_past(&owner->data, seen))
            return e;
    }
}

static void test_udp(void)
{
    static Events a, b, c;
    static uint8_t out[1400], in[1400];
    NetworkConnection *one, *two, *same;
    NetworkAddress to, from;
    size_t got;
    static const size_t sizes[] = { 0, 1, 1400 };

    CHECK(network_open_udp(current, 0, &a, &one) == OK);
    CHECK(network_open_udp(current, 0, &b, &two) == OK);
    CHECK(port_of(one) != 0 && port_of(two) != 0 && port_of(one) != port_of(two));
    CHECK(network_open_udp(current, port_of(one), &c, &same) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(network_receive_from(current, two, &from, in, sizeof in, &got) ==
          ERROR_NETWORK_TRY_LATER);

    for (size_t i = 0; i < sizeof out; i++)
        out[i] = pattern(i, 3);
    to = local(port_of(two));
    for (unsigned i = 0; i < 3; i++) {
        CHECK(network_send_to(current, one, &to, out, sizes[i]) == OK);
        CHECK(receive_message(two, &b, &from, in, sizeof in, &got) == OK);
        CHECK(got == sizes[i] && memcmp(in, out, got) == 0);
        CHECK(from.bytes[0] == 127 && from.port == port_of(one));
    }
    CHECK(network_send_to(current, one, &to, out, 100) == OK);
    memset(in, 0, sizeof in);
    CHECK(receive_message(two, &b, &from, in, 10, &got) == OK);
    CHECK(got == 100 && memcmp(in, out, 10) == 0 && in[10] == 0);
    CHECK(network_receive_from(current, two, &from, in, sizeof in, &got) ==
          ERROR_NETWORK_TRY_LATER);

    static uint8_t huge[70000];
    CHECK(network_send_to(current, one, &to, huge, sizeof huge) == ERROR_BAD_REQUEST);

    /* Nobody there: no harm. */
    close_it(two, &b);
    CHECK(network_send_to(current, one, &to, out, 1) == OK);
    thread_sleep(20);
    CHECK(network_send_to(current, one, &to, out, 1) == OK);
    CHECK(network_receive_from(current, one, &from, in, sizeof in, &got) ==
          ERROR_NETWORK_TRY_LATER);
    CHECK(count(&a.failed) == 0);

    CHECK(network_send(current, one, out, 1, &got) == ERROR_BAD_REQUEST);
    CHECK(network_receive(current, one, in, 1, &got) == ERROR_BAD_REQUEST);
    CHECK(network_end_sending(current, one) == ERROR_BAD_REQUEST);
    CHECK(network_set_option(current, one, NETWORK_KEEPALIVE, 1) == ERROR_BAD_REQUEST);
    to.port = 0;
    CHECK(network_send_to(current, one, &to, out, 1) == ERROR_BAD_REQUEST);
    to = local(1);
    to.v6 = true;
    CHECK(network_send_to(current, one, &to, out, 1) == ERROR_NOT_SUPPORTED);
    close_it(one, &a);
}

/* ---- Low ports ---- */

/* Ports below 1024 plus the offset that nothing on this PC uses, so that tests can run at once. */
static void test_offset(unsigned offset)
{
    static Events s, a, b, u, v;
    NetworkConnection *server, *c, *d, *named, *asker;
    NetworkAddress from, to;
    size_t n;
    char buf[16];

    CHECK(network_serve(current, 80, &s, &server) == OK);
    CHECK(port_of(server) == 80);
    if (connect_pair(server, 80, &s, &c, &a, &d, &b)) {
        CHECK(port_of(d) == 80 && port_of(c) != 80);
        close_it(c, &a);
        close_it(d, &b);
    }
    int fd = plain_connect((uint16_t)(80 + offset));
    static Events plain;
    d = accept_one(server, &s, &plain, &from);
    CHECK(d && port_of(d) == 80);
    if (d)
        close_it(d, &plain);
    close(fd);
    close_it(server, &s);

    CHECK(network_open_udp(current, 53, &u, &named) == OK);
    CHECK(network_open_udp(current, 0, &v, &asker) == OK);
    CHECK(port_of(named) == 53);
    to = local(53);
    CHECK(network_send_to(current, asker, &to, "question", 8) == OK);
    CHECK(receive_message(named, &u, &from, buf, sizeof buf, &n) == OK && n == 8);
    CHECK(network_send_to(current, named, &from, "answer", 6) == OK);
    CHECK(receive_message(asker, &v, &from, buf, sizeof buf, &n) == OK && n == 6);
    CHECK(from.port == 53);
    close_it(named, &u);
    close_it(asker, &v);
}

/* ---- Limits and restarts ---- */

static void test_too_many(void)
{
    static Events o[34], extra;
    NetworkConnection *c[34], *server;
    uint16_t port;
    NetworkAddress from;

    server = serve_any(&o[0], &port);
    for (int i = 1; i < 32; i++)
        CHECK(network_open_udp(current, 0, &o[i], &c[i]) == OK);
    CHECK(network_open_udp(current, 0, &o[32], &c[32]) == ERROR_NO_MEMORY);
    NetworkAddress to = local(port);
    CHECK(network_connect(current, &to, &o[32], &c[32]) == ERROR_NO_MEMORY);
    CHECK(network_serve(current, 0, &o[32], &c[32]) == ERROR_NO_MEMORY);

    /* A visitor stays until there is room for it. */
    int fd = plain_connect(port);
    CHECK(wait_past(&o[0].visitor, 0));
    CHECK(network_accept(current, server, &extra, &c[32], &from) == ERROR_NO_MEMORY);
    close_it(c[31], &o[31]);
    CHECK(network_accept(current, server, &extra, &c[32], &from) == OK);
    close_it(c[32], &extra);
    close(fd);

    for (int i = 1; i < 31; i++)
        close_it(c[i], &o[i]);
    close_it(server, &o[0]);
}

static void test_wrong(void)
{
    static Events o;
    NetworkConnection *c;
    NetworkAddress to = local(0);

    CHECK(network_connect(current, &to, &o, &c) == ERROR_BAD_REQUEST);
    to.port = 1234;
    to.v6 = true;
    CHECK(network_connect(current, &to, &o, &c) == ERROR_NOT_SUPPORTED);
}

/* ---- The driver's list ---- */

enum { NUMBER, KIND, PORT, CONNECTING, FAILED, ROWS };

static ItemStatus read_connection(unsigned number, ValueData data[ROWS])
{
    PartValue list = { 0 };

    CHECK(part_value_find(&network_driver.common.part, "connections", &list));
    return part_value_item(&list, number, data, ROWS);
}

static bool connection_is(const ValueData data[ROWS], const char *kind, uint16_t port, bool failed)
{
    PartValue list = { 0 };
    char text[VALUE_TEXT_SIZE];

    part_value_find(&network_driver.common.part, "connections", &list);
    value_to_text(&list.row->item[KIND], &data[KIND], text, sizeof text);
    return strcmp(text, kind) == 0 && data[PORT].unsigned_number == port &&
           !data[CONNECTING].boolean && data[FAILED].boolean == failed;
}

static void test_list(void)
{
    static Events s, a, b, u;
    NetworkConnection *server = NULL, *c, *d, *udp = NULL;
    ValueData found[4][ROWS] = { 0 };

    CHECK(read_connection(0, found[0]) == ITEM_NONE);
    CHECK(network_serve(current, 80, &s, &server) == OK);
    if (!connect_pair(server, 80, &s, &c, &a, &d, &b))
        return;
    CHECK(network_open_udp(current, 0, &u, &udp) == OK);

    /* The newest first. */
    for (unsigned i = 0; i < 4; i++)
        CHECK(read_connection(i, found[i]) == ITEM_OK);
    CHECK(read_connection(4, found[0]) == ITEM_NONE);
    CHECK(connection_is(found[0], "udp", 0, false));
    CHECK(connection_is(found[1], "tcp", 80, false)); /* accepted: the server's port */
    CHECK(connection_is(found[2], "tcp", 0, false));
    CHECK(connection_is(found[3], "server", 80, false));
    for (unsigned i = 0; i < 3; i++)
        CHECK(found[i][NUMBER].unsigned_number > found[i + 1][NUMBER].unsigned_number);

    close_it(udp, &u);
    close_it(d, &b);
    close_it(c, &a);
    CHECK(read_connection(0, found[0]) == ITEM_OK && connection_is(found[0], "server", 80, false));
    close_it(server, &s);
    CHECK(read_connection(0, found[0]) == ITEM_NONE);
}

static void test_restart(void)
{
    static Events s, a, b, after, u;
    NetworkConnection *server, *c, *d, *udp;
    uint16_t port;
    char buf[8];

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &c, &a, &d, &b))
        return;
    /* The other side, outside the driver, sees the end. */
    int fd = plain_connect(port);
    NetworkConnection *plain;
    static Events p;
    NetworkAddress from;
    plain = accept_one(server, &s, &p, &from);
    CHECK(plain != NULL);

    CHECK(driver_restart(&network_driver.common) == OK);
    s.closed = a.closed = b.closed = p.closed = true;
    CHECK(removed == 1 && current);
    CHECK(recv(fd, buf, sizeof buf, 0) == 0);
    close(fd);

    CHECK(network_serve(current, port, &after, &server) == OK);
    fd = plain_connect(port);
    CHECK(wait_past(&after.visitor, 0));
    close(fd);
    close_it(server, &after);
    CHECK(network_open_udp(current, 0, &u, &udp) == OK); /* left open for drivers_stop */
}

void kernel_main(void)
{
    uint16_t random;

    test_thread = thread_self();
    lock_init(&events_lock);
    /* Tests run at once: each has its own low ports, below those Linux gives out itself. */
    random_bytes(&random, sizeof random);
    unsigned offset = 10000 + random % 20000;
    network_init(offset);
    events_register(&events.common);
    drivers_start(platform_drivers);
    if (!current) {
        CHECK(!"the network is there");
        test_end();
    }

    test_both_ways();
    test_full();
    test_refused_and_broken();
    test_close_with_unread_data();
    test_ports_and_visitors();
    test_connect_and_close();
    test_udp();
    test_offset(offset);
    test_too_many();
    test_wrong();
    test_list();
    test_restart();
    drivers_stop();
    CHECK(!current);
    test_end();
}

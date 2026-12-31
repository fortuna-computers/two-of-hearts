/* The network's driver, through network.h, on 127.0.0.1, in the emulator and on the Nano. Both ends
 * are the driver's own. test/pc/network.c has what needs another one. */
#include "devices/network.h"

#include <string.h>

#include "network-common.h"
#include "test.h"

#define BIG (1024 * 1024)
#define CHUNK 65536
#define LARGEST_MESSAGE 65507 /* of UDP */
#define MOST 32               /* connections, servers and UDP ports */

static Driver **only_network;

/* Filled with zeros. */
static void *big_buffer(size_t size)
{
    void *p = mem_alloc(size);

    if (!p) {
        CHECK(!"there is memory");
        test_end();
    }
    return memset(p, 0, size);
}

/* ---- TCP ---- */

static void test_both_ways(void)
{
    static Events s, a, b;
    uint8_t *out[2], *in[2], buf[64];
    NetworkConnection *server, *c[2];
    size_t sent[2] = { 0 }, received[2] = { 0 }, got;
    uint16_t port;

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &c[0], &a, &c[1], &b))
        return;
    CHECK(count(&a.connected) == 1 && count(&a.connected_before_data) == 0);
    for (int side = 0; side < 2; side++) {
        out[side] = big_buffer(BIG);
        in[side] = big_buffer(BIG);
        for (size_t i = 0; i < BIG; i++)
            out[side][i] = pattern(i, (unsigned)side);
    }

    /* Each side sends and receives what it can, until both have everything. Now and then nobody
     * reads for a while, so that all the memory on the way fills up. */
    uint64_t end_us = time_now_us() + 20 * 1000000;
    for (unsigned round = 1; (received[0] < BIG || received[1] < BIG) && time_now_us() < end_us;
         round++) {
        bool reads = round % 16 != 0, moved = false;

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
            if (!reads || *at == BIG)
                continue;
            Error e = network_receive(current, c[side], in[1 - side] + *at, BIG - *at, &n);
            CHECK(e == OK || e == ERROR_NETWORK_TRY_LATER);
            if (e == OK) {
                *at += n;
                moved = true;
            }
        }
        if (!moved || !reads)
            thread_sleep(5);
    }
    CHECK(memcmp(in[0], out[0], BIG) == 0 && memcmp(in[1], out[1], BIG) == 0);
    for (int side = 0; side < 2; side++) {
        mem_free(out[side]);
        mem_free(in[side]);
    }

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

/* Sends until there is no more room, also after a moment. Returns how much that was. */
static size_t fill_up(NetworkConnection *c, Events *owner)
{
    uint8_t *buf = big_buffer(CHUNK);
    size_t total = 0, sent;

    for (;;) {
        int seen = count(&owner->room);
        Error e = network_send(current, c, buf, CHUNK, &sent);

        total += sent;
        if (e == OK && total < 256 * BIG)
            continue;
        CHECK(e == ERROR_NETWORK_TRY_LATER);
        for (uint64_t start_us = time_now_us(); time_now_us() - start_us < 50000;)
            thread_sleep(10);
        if (count(&owner->room) == seen)
            break;
    }
    mem_free(buf);
    return total;
}

static void test_full(void)
{
    static Events s, a, b;
    NetworkConnection *server, *from, *to;
    uint16_t port;
    size_t got, received = 0;
    uint8_t *buf = big_buffer(CHUNK);

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &from, &a, &to, &b))
        return;
    size_t total = fill_up(from, &a);
    int seen = count(&a.room);
    while (received < total) {
        if (receive_some(to, &b, buf, CHUNK, &got) != OK || got == 0)
            break;
        received += got;
    }
    CHECK(received == total);
    CHECK(wait_past(&a.room, seen));
    CHECK(network_send(current, from, buf, 1, &got) == OK && got == 1);
    mem_free(buf);
    close_it(from, &a);
    close_it(to, &b);
    close_it(server, &s);
}

static void check_broken(NetworkConnection *c, Events *owner, Error error)
{
    uint8_t buf[16];
    size_t n;

    if (wait_past(&owner->failed, 0))
        CHECK(owner->error == error);
    CHECK(network_send(current, c, "x", 1, &n) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_receive(current, c, buf, sizeof buf, &n) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(network_end_sending(current, c) == ERROR_NETWORK_CONNECTION_LOST);
    thread_sleep(20);
    CHECK(count(&owner->failed) == 1);
    close_it(c, owner);
}

static void test_refused_and_broken(void)
{
    static Events refused, s, s2, a, b, waiting;
    NetworkConnection *server, *c, *other;
    NetworkAddress to;
    uint16_t port;
    size_t n;

    /* A port that was just free, and has no server. */
    server = serve_any(&s, &port);
    close_it(server, &s);
    to = local(port);
    CHECK(network_connect(current, NULL, &to, &refused, &c) == OK);
    check_broken(c, &refused, ERROR_NETWORK_REFUSED);
    CHECK(refused.connected == 0);

    /* Data for a side that has closed is answered with a reset. */
    server = serve_any(&s2, &port);
    if (!connect_pair(server, port, &s2, &c, &a, &other, &b))
        return;
    close_it(other, &b);
    CHECK(network_send(current, c, "x", 1, &n) == OK);
    check_broken(c, &a, ERROR_NETWORK_CONNECTION_LOST);

    /* So is a visitor whose server closes without accepting it. */
    int seen = count(&s2.visitor);
    to = local(port);
    CHECK(network_connect(current, NULL, &to, &waiting, &c) == OK);
    CHECK(wait_past(&waiting.connected, 0) && wait_past(&s2.visitor, seen));
    close_it(server, &s2);
    check_broken(c, &waiting, ERROR_NETWORK_CONNECTION_LOST);
}

static void test_options_and_wrong_kinds(void)
{
    static Events a, b, a2, b2;
    NetworkConnection *server, *c, *other;
    NetworkAddress to = local(1);
    uint16_t port;
    uint8_t buf[16];
    size_t n;
    int value;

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
    NetworkConnection *server, *from, *to;
    uint16_t port;
    size_t got, received = 0;
    uint8_t *buf = big_buffer(CHUNK);

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &from, &a, &to, &b))
        return;
    CHECK(network_send(current, to, "unread", 6, &got) == OK);
    CHECK(wait_past(&a.data, 0));
    size_t total = fill_up(from, &a); /* much of it is still to be sent */
    close_it(from, &a);
    for (;;) {
        Error e = receive_some(to, &b, buf, CHUNK, &got);

        CHECK(e == OK);
        if (e != OK || got == 0)
            break;
        received += got;
    }
    CHECK(received == total);
    mem_free(buf);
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
    CHECK(network_serve(current, any(port), &s2, &again) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(network_accept(current, server, &a, &first, &from) == ERROR_NETWORK_TRY_LATER);

    /* The same port again, right after a server with an open connection was closed. */
    if (!connect_pair(server, port, &s, &first, &a, &second, &b))
        return;
    close_it(second, &b);
    close_it(server, &s);
    CHECK(network_serve(current, any(port), &s2, &server) == OK);
    close_it(first, &a);

    for (int i = 0; i < 3; i++) {
        NetworkAddress to = local(port);

        CHECK(network_connect(current, NULL, &to, &visitors[i], &c[i]) == OK);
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

static void test_visitor_that_left(void)
{
    static Events s, a, b;
    NetworkConnection *server, *c, *visitor;
    NetworkAddress to, from;
    uint16_t port;
    uint8_t buf[16];
    size_t n;

    server = serve_any(&s, &port);
    to = local(port);
    CHECK(network_connect(current, NULL, &to, &a, &c) == OK);
    CHECK(wait_past(&a.connected, 0) && wait_past(&s.visitor, 0));
    CHECK(network_send(current, c, "hello", 5, &n) == OK && n == 5);
    close_it(c, &a);
    thread_sleep(20);

    visitor = accept_one(server, &s, &b, &from);
    if (!visitor)
        return;
    CHECK(wait_past(&b.data, 0)); /* although it all came before */
    CHECK(receive_some(visitor, &b, buf, sizeof buf, &n) == OK && n == 5 &&
          memcmp(buf, "hello", 5) == 0);
    CHECK(receive_some(visitor, &b, buf, sizeof buf, &n) == OK && n == 0);
    CHECK(count(&b.failed) == 0);
    close_it(visitor, &b);
    close_it(server, &s);
}

/* Closing while events are on their way: none may come afterwards (close_it). */
static void test_connect_and_close(void)
{
    static Events s;
    Events *a = big_buffer(200 * sizeof *a), *b = big_buffer(200 * sizeof *b);
    NetworkConnection *server, *from, *to;
    uint16_t port;
    NetworkAddress address;
    size_t n;

    server = serve_any(&s, &port);
    for (int i = 0; i < 200; i++) {
        NetworkAddress target = local(port);

        CHECK(network_connect(current, NULL, &target, &a[i], &from) == OK);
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
    close_it(server, &s); /* a and b stay: an event too many would find them closed */
}

static void use_one(NetworkConnection *server, uint16_t port, Events *server_owner)
{
    Events *a = big_buffer(2 * sizeof *a);
    NetworkConnection *from, *to;
    char buf[8];
    size_t n;

    if (!connect_pair(server, port, server_owner, &from, &a[0], &to, &a[1]))
        return;
    CHECK(network_send(current, from, "data", 4, &n) == OK);
    CHECK(receive_some(to, &a[1], buf, sizeof buf, &n) == OK && n == 4);
    close_it(from, &a[0]);
    CHECK(receive_some(to, &a[1], buf, sizeof buf, &n) == OK && n == 0);
    close_it(to, &a[1]);
    mem_free(a);
}

/* The first hundred leave as many old connections as the driver keeps for a while; from then on
 * each new one takes the place of an old one. */
static void test_memory(void)
{
    static Events s;
    uint16_t port;
    NetworkConnection *server = serve_any(&s, &port);
    size_t before = 0;

    for (int i = 0; i < 200; i++) {
        if (i == 100) {
            thread_sleep(50);
            before = mem_free_size();
        }
        use_one(server, port, &s);
    }
    thread_sleep(50);
    size_t after = mem_free_size();
    CHECK(after + 4096 >= before && after <= before + 4096);
    close_it(server, &s);
}

/* ---- UDP ---- */

static void test_udp(void)
{
    static Events a, b, c;
    uint8_t *out = big_buffer(LARGEST_MESSAGE + 1), *in = big_buffer(LARGEST_MESSAGE);
    NetworkConnection *one, *two, *same;
    NetworkAddress to, from;
    size_t got;
    static const size_t sizes[] = { 0, 1, 1400, LARGEST_MESSAGE };

    CHECK(network_open_udp(current, any(0), &a, &one) == OK);
    CHECK(network_open_udp(current, any(0), &b, &two) == OK);
    CHECK(port_of(one) != 0 && port_of(two) != 0 && port_of(one) != port_of(two));
    CHECK(network_open_udp(current, any(port_of(one)), &c, &same) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(network_receive_from(current, two, &from, in, LARGEST_MESSAGE, &got) ==
          ERROR_NETWORK_TRY_LATER);

    for (size_t i = 0; i < LARGEST_MESSAGE; i++)
        out[i] = pattern(i, 3);
    to = local(port_of(two));
    for (unsigned i = 0; i < 4; i++) {
        CHECK(network_send_to(current, one, &to, out, sizes[i]) == OK);
        CHECK(receive_message(two, &b, &from, in, LARGEST_MESSAGE, &got) == OK);
        CHECK(got == sizes[i] && memcmp(in, out, got) == 0);
        CHECK(from.bytes[0] == 127 && from.port == port_of(one));
    }
    CHECK(network_send_to(current, one, &to, out, 100) == OK);
    memset(in, 0, 100);
    CHECK(receive_message(two, &b, &from, in, 10, &got) == OK);
    CHECK(got == 100 && memcmp(in, out, 10) == 0 && in[10] == 0);
    CHECK(network_receive_from(current, two, &from, in, LARGEST_MESSAGE, &got) ==
          ERROR_NETWORK_TRY_LATER);

    CHECK(network_send_to(current, one, &to, out, LARGEST_MESSAGE + 1) == ERROR_BAD_REQUEST);

    /* Nobody there: no harm. */
    close_it(two, &b);
    CHECK(network_send_to(current, one, &to, out, 1) == OK);
    thread_sleep(20);
    CHECK(network_send_to(current, one, &to, out, 1) == OK);
    CHECK(network_receive_from(current, one, &from, in, LARGEST_MESSAGE, &got) ==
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
    mem_free(out);
    mem_free(in);
    close_it(one, &a);
}

/* More than a port keeps on the Nano: what comes out is whole and in order, and the rest is
 * counted, if the driver counts it. */
static void test_many_messages(void)
{
    static Events a, b;
    enum { SENT = 40 };
    NetworkConnection *one, *two;
    NetworkAddress to, from;
    PartValue lost = { 0 };
    ValueData before = { 0 }, after = { 0 };
    unsigned number, last = 0, received = 0;
    size_t got;

    bool counts = part_value_find(&only_network[0]->part, "messages_lost", &lost);
    if (counts)
        CHECK(part_value_read(&lost, &before) == OK);
    CHECK(network_open_udp(current, any(0), &a, &one) == OK);
    CHECK(network_open_udp(current, any(0), &b, &two) == OK);
    to = local(port_of(two));
    for (number = 1; number <= SENT; number++)
        CHECK(network_send_to(current, one, &to, &number, sizeof number) == OK);
    thread_sleep(100);
    while (network_receive_from(current, two, &from, &number, sizeof number, &got) == OK) {
        CHECK(got == sizeof number && number == last + 1);
        last = number;
        received++;
    }
    CHECK(received >= 32);
    if (counts) {
        CHECK(part_value_read(&lost, &after) == OK);
        CHECK(after.unsigned_number - before.unsigned_number == SENT - received);
    }
    close_it(one, &a);
    close_it(two, &b);
}

/* ---- This side's address ---- */

static NetworkAddress address_of(NetworkConnection *c)
{
    NetworkAddress a = { 0 };

    CHECK(network_local_address(current, c, &a) == OK);
    return a;
}

static bool is_local(NetworkConnection *c, uint16_t port)
{
    const NetworkAddress a = address_of(c), wanted = local(port);

    return !a.v6 && a.port == port && memcmp(a.bytes, wanted.bytes, 4) == 0;
}

/* A port that nothing used a moment ago. */
static uint16_t free_port(void)
{
    static Events s[4];
    static unsigned used;
    uint16_t port;
    Events *owner = &s[used++];

    close_it(serve_any(owner, &port), owner);
    return port;
}

/* Connects from there, and says whether the server sees it come from where the connection says.
 * An old connection may still be ending: it tries for a moment. */
static bool comes_from(const NetworkAddress *here, NetworkConnection *server, Events *s,
                       NetworkConnection **c, Events *a, NetworkConnection **d, Events *b)
{
    const NetworkAddress to = local(port_of(server));
    const uint64_t end_us = time_now_us() + 3000000;
    NetworkAddress from;
    Error e;

    while ((e = network_connect(current, here, &to, a, c)) == ERROR_NETWORK_PORT_IN_USE &&
           time_now_us() < end_us)
        thread_sleep(10);
    CHECK(e == OK);
    if (e != OK)
        return false;
    *d = accept_one(server, s, b, &from);
    if (!*d || !wait_past(&a->connected, 0))
        return false;
    return is_local(*c, from.port) && from.bytes[0] == 127 && from.bytes[3] == 1 &&
           (!here->port || here->port == from.port);
}

static void test_server_at_address(void)
{
    static Events s[2], a[2], b[2], again;
    NetworkConnection *server, *c, *d;

    for (int i = 0; i < 2; i++) {
        const NetworkAddress at = local(i == 0 ? 0 : free_port());

        CHECK(network_serve(current, &at, &s[i], &server) == OK);
        const uint16_t port = port_of(server);
        CHECK(port != 0 && (i == 0 || port == at.port) && is_local(server, port));
        const NetworkAddress same = local(port);
        CHECK(network_serve(current, &same, &again, &c) == ERROR_NETWORK_PORT_IN_USE);
        if (connect_pair(server, port, &s[i], &c, &a[i], &d, &b[i])) {
            CHECK(is_local(d, port));
            close_it(c, &a[i]);
            close_it(d, &b[i]);
        }
        close_it(server, &s[i]);
    }
}

static void test_connection_from(void)
{
    static Events s, s2, a[6], b[6], refused;
    NetworkConnection *server, *other, *c, *d, *c2, *d2;
    uint16_t port, other_port;
    char buf[4];
    size_t n;

    server = serve_any(&s, &port);
    other = serve_any(&s2, &other_port);
    const NetworkAddress here = local(free_port()), to = local(port);

    /* The same port again right after a connection to the same server, whichever side ended it. */
    for (int i = 0; i < 3; i++) {
        if (!comes_from(&here, server, &s, &c, &a[i], &d, &b[i])) {
            CHECK(!"it comes from its own port");
            return;
        }
        if (i == 2)
            break;
        NetworkConnection *first = i == 0 ? d : c, *second = i == 0 ? c : d;
        Events *first_owner = i == 0 ? &b[i] : &a[i], *second_owner = i == 0 ? &a[i] : &b[i];
        close_it(first, first_owner);
        CHECK(receive_some(second, second_owner, buf, sizeof buf, &n) == OK && n == 0);
        close_it(second, second_owner);
    }

    /* While it is open: not to the same server, but to another. */
    CHECK(network_connect(current, &here, &to, &refused, &c2) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(comes_from(&here, other, &s2, &c2, &a[3], &d2, &b[3]));
    close_it(c2, &a[3]);
    close_it(d2, &b[3]);
    close_it(c, &a[2]);
    close_it(d, &b[2]);

    /* Only the address, and only the port. */
    const NetworkAddress address_only = local(0);
    CHECK(comes_from(&address_only, server, &s, &c, &a[4], &d, &b[4]));
    CHECK(port_of(c) != 0);
    close_it(c, &a[4]);
    close_it(d, &b[4]);
    CHECK(comes_from(any(free_port()), server, &s, &c, &a[5], &d, &b[5]));
    close_it(c, &a[5]);
    close_it(d, &b[5]);
    close_it(server, &s);
    close_it(other, &s2);
}

static void test_udp_at_address(void)
{
    static Events a, b, again;
    const NetworkAddress at = local(free_port());
    NetworkConnection *one, *two, *same;
    NetworkAddress to, from;
    char buf[8];
    size_t n;

    CHECK(network_open_udp(current, &at, &a, &one) == OK);
    CHECK(network_open_udp(current, any(0), &b, &two) == OK);
    CHECK(is_local(one, at.port));
    CHECK(network_open_udp(current, &at, &again, &same) == ERROR_NETWORK_PORT_IN_USE);
    to = local(port_of(two));
    CHECK(network_send_to(current, one, &to, "from", 4) == OK);
    CHECK(receive_message(two, &b, &from, buf, sizeof buf, &n) == OK && n == 4);
    CHECK(from.port == at.port && from.bytes[0] == 127 && from.bytes[3] == 1);
    CHECK(network_send_to(current, two, &from, "back", 4) == OK);
    CHECK(receive_message(one, &a, &from, buf, sizeof buf, &n) == OK && n == 4);
    close_it(one, &a);
    close_it(two, &b);
}

static void all_refuse(const NetworkAddress *here, Error error)
{
    static Events o;
    const NetworkAddress to = local(1);
    NetworkConnection *c;

    CHECK(network_connect(current, here, &to, &o, &c) == error);
    CHECK(network_serve(current, here, &o, &c) == error);
    CHECK(network_open_udp(current, here, &o, &c) == error);
}

static void test_wrong_address(void)
{
    const NetworkAddress foreign = { .bytes = { 192, 0, 2, 1 } };
    const NetworkAddress v6 = { .v6 = true, .bytes = { [15] = 1 } };
    PartValue list = { 0 };
    ValueData row[8];

    all_refuse(&foreign, ERROR_BAD_REQUEST);
    all_refuse(&v6, ERROR_NOT_SUPPORTED);
    CHECK(part_value_find(&only_network[0]->part, "connections", &list));
    CHECK(part_value_item(&list, 0, row, 8) == ITEM_NONE); /* nothing stays open */
}

/* ---- Limits and restarts ---- */

static void test_too_many(void)
{
    static Events o[MOST + 1], extra;
    NetworkConnection *c[MOST + 1], *server;
    uint16_t port;
    NetworkAddress from;

    server = serve_any(&o[0], &port);
    NetworkAddress to = local(port);
    CHECK(network_connect(current, NULL, &to, &o[1], &c[1]) == OK);
    for (int i = 2; i < MOST; i++)
        CHECK(network_open_udp(current, any(0), &o[i], &c[i]) == OK);
    CHECK(network_open_udp(current, any(0), &o[MOST], &c[MOST]) == ERROR_NO_MEMORY);
    CHECK(network_connect(current, NULL, &to, &o[MOST], &c[MOST]) == ERROR_NO_MEMORY);
    CHECK(network_serve(current, any(0), &o[MOST], &c[MOST]) == ERROR_NO_MEMORY);

    /* A visitor stays until there is room for it. */
    CHECK(wait_past(&o[0].visitor, 0));
    CHECK(network_accept(current, server, &extra, &c[MOST], &from) == ERROR_NO_MEMORY);
    close_it(c[MOST - 1], &o[MOST - 1]);
    CHECK(network_accept(current, server, &extra, &c[MOST], &from) == OK);
    close_it(c[MOST], &extra);

    for (int i = 1; i < MOST - 1; i++)
        close_it(c[i], &o[i]);
    close_it(server, &o[0]);
}

static void test_wrong(void)
{
    static Events o;
    NetworkConnection *c;
    NetworkAddress to = local(0);

    CHECK(network_connect(current, NULL, &to, &o, &c) == ERROR_BAD_REQUEST);
    to.port = 1234;
    to.v6 = true;
    CHECK(network_connect(current, NULL, &to, &o, &c) == ERROR_NOT_SUPPORTED);
}

/* ---- The driver's list ---- */

enum { NUMBER, KIND, PORT, CONNECTING, FAILED, ROWS };

static ItemStatus read_connection(unsigned number, ValueData data[ROWS])
{
    PartValue list = { 0 };

    CHECK(part_value_find(&only_network[0]->part, "connections", &list));
    return part_value_item(&list, number, data, ROWS);
}

static bool connection_is(const ValueData data[ROWS], const char *kind)
{
    PartValue list = { 0 };
    char text[VALUE_TEXT_SIZE];

    part_value_find(&only_network[0]->part, "connections", &list);
    value_to_text(&list.row->item[KIND], &data[KIND], text, sizeof text);
    return strcmp(text, kind) == 0 && !data[CONNECTING].boolean && !data[FAILED].boolean;
}

static void test_list(void)
{
    static Events s, a, b, u;
    NetworkConnection *server, *c, *d, *udp = NULL;
    ValueData found[4][ROWS] = { 0 };
    uint16_t port;

    CHECK(read_connection(0, found[0]) == ITEM_NONE);
    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &c, &a, &d, &b))
        return;
    CHECK(network_open_udp(current, any(0), &u, &udp) == OK);

    /* The newest first. */
    for (unsigned i = 0; i < 4; i++)
        CHECK(read_connection(i, found[i]) == ITEM_OK);
    CHECK(read_connection(4, found[0]) == ITEM_NONE);
    CHECK(connection_is(found[0], "udp"));
    CHECK(connection_is(found[1], "tcp"));
    CHECK(connection_is(found[2], "tcp"));
    CHECK(connection_is(found[3], "server"));
    /* An accepted one has the server's port. */
    CHECK(found[1][PORT].unsigned_number == found[3][PORT].unsigned_number);
    for (unsigned i = 0; i < 3; i++)
        CHECK(found[i][NUMBER].unsigned_number > found[i + 1][NUMBER].unsigned_number);

    close_it(udp, &u);
    close_it(d, &b);
    close_it(c, &a);
    CHECK(read_connection(0, found[0]) == ITEM_OK && connection_is(found[0], "server"));
    close_it(server, &s);
    CHECK(read_connection(0, found[0]) == ITEM_NONE);
}

static void test_restart(void)
{
    static Events s, a, b, w, after, a2, b2, u;
    NetworkConnection *server, *c, *d, *waiting, *udp;
    uint16_t port;

    server = serve_any(&s, &port);
    if (!connect_pair(server, port, &s, &c, &a, &d, &b))
        return;
    /* And a visitor that nobody has accepted. */
    int seen = count(&s.visitor);
    NetworkAddress to = local(port);
    CHECK(network_connect(current, NULL, &to, &w, &waiting) == OK);
    CHECK(wait_past(&w.connected, 0) && wait_past(&s.visitor, seen));

    CHECK(driver_restart(only_network[0]) == OK);
    lock(&events_lock);
    s.closed = a.closed = b.closed = w.closed = true;
    unlock(&events_lock);
    CHECK(removed == 1 && current);

    /* The same port, although its connections have just ended. */
    CHECK(network_serve(current, any(port), &after, &server) == OK);
    if (connect_pair(server, port, &after, &c, &a2, &d, &b2)) {
        close_it(c, &a2);
        close_it(d, &b2);
    }
    close_it(server, &after);
    CHECK(network_open_udp(current, any(0), &u, &udp) == OK); /* left open for drivers_stop */
}

void kernel_main(void)
{
    only_network = network_only();
    network_test_begin();
    drivers_start(only_network);
    if (!current) {
        CHECK(!"the network is there");
        test_end();
    }

    test_both_ways();
    test_full();
    test_refused_and_broken();
    test_options_and_wrong_kinds();
    test_close_with_unread_data();
    test_ports_and_visitors();
    test_visitor_that_left();
    test_connect_and_close();
    test_memory();
    test_udp();
    test_many_messages();
    test_server_at_address();
    test_connection_from();
    test_udp_at_address();
    test_wrong_address();
    test_too_many();
    test_wrong();
    test_list();
    test_restart();
    drivers_stop();
    CHECK(!current);
    test_end();
}

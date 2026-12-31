/* The emulator's network, where the other side is one of Linux's sockets, and its low ports. The rest
 * is in test/kernel/network.c. Only on 127.0.0.1, so it works without a network. */
#include "devices/network.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "network-common.h"
#include "pc.h"
#include "test.h"

/* A socket of Linux's, connected to a port at 127.0.0.<last>. -1 if it was refused. */
static int plain_connect_at(uint8_t last, uint16_t port)
{
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(port),
                              .sin_addr.s_addr = htonl(0x7f000000u | last) };
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (connect(fd, (struct sockaddr *)&to, sizeof to) == 0)
        return fd;
    CHECK(errno == ECONNREFUSED);
    close(fd);
    return -1;
}

static int plain_connect(uint16_t port)
{
    int fd = plain_connect_at(1, port);

    CHECK(fd >= 0);
    return fd;
}

/* The other side breaks the connection. First the event, then the send. */
static void test_reset(void)
{
    NetworkConnection *c;
    NetworkAddress to;
    uint8_t buf[16];
    size_t n;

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
        CHECK(network_connect(current, NULL, &to, co, &c) == OK);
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

    CHECK(network_serve(current, any(80), &s, &server) == OK);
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

    /* A low port as this side's of a connection, and a server only at 127.0.0.1. */
    static Events one_owner, c_events, d_events;
    NetworkAddress here = local(80);
    CHECK(network_serve(current, &here, &one_owner, &server) == OK);
    int refused = plain_connect_at(2, (uint16_t)(80 + offset));
    CHECK(refused < 0);
    here = local(81);
    to = local(80);
    CHECK(network_connect(current, &here, &to, &c_events, &c) == OK);
    d = accept_one(server, &one_owner, &d_events, &from);
    CHECK(from.port == 81 && port_of(c) == 81);
    close_it(c, &c_events);
    if (d)
        close_it(d, &d_events);
    close_it(server, &one_owner);

    CHECK(network_open_udp(current, any(53), &u, &named) == OK);
    CHECK(network_open_udp(current, any(0), &v, &asker) == OK);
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

/* ---- Restarts ---- */

/* The other side, outside the driver, sees the end. */
static void test_restart(void)
{
    static Events s, p, after;
    NetworkConnection *server;
    NetworkAddress from;
    uint16_t port;
    char buf[8];

    server = serve_any(&s, &port);
    int fd = plain_connect(port);
    CHECK(accept_one(server, &s, &p, &from) != NULL);

    CHECK(driver_restart(&network_driver.common) == OK);
    s.closed = p.closed = true;
    CHECK(removed == 1 && current);
    CHECK(recv(fd, buf, sizeof buf, 0) == 0);
    close(fd);

    CHECK(network_serve(current, any(port), &after, &server) == OK);
    fd = plain_connect(port);
    CHECK(wait_past(&after.visitor, 0));
    close(fd);
    close_it(server, &after);
}

void kernel_main(void)
{
    uint16_t random;

    /* Tests run at once: each has its own low ports, below those Linux gives out itself. */
    random_bytes(&random, sizeof random);
    unsigned offset = 10000 + random % 20000;
    network_init(offset);
    network_test_begin();
    drivers_start(platform_drivers);
    if (!current) {
        CHECK(!"the network is there");
        test_end();
    }

    test_reset();
    test_offset(offset);
    test_restart();
    drivers_stop();
    CHECK(!current);
    test_end();
}

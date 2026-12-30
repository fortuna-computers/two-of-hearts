/* /net/tcp with the emulator's network: connections to a server of Linux, on this PC. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "driver.h"
#include "module.h"
#include "pc.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define BIG (1024 * 1024)
#define SOON_MS (SOON_US / 1000)
#define STACK 8192

static Driver *const drivers[] = { &network_driver.common, NULL };
static uint8_t to_server[BIG], to_us[BIG], at_server[BIG], at_us[BIG];

/* ---- The server: one visitor at a time ---- */

static int listener, visitor;
static uint16_t port;
static atomic_bool sent, received; /* the server is done with it */

static void listen_on_linux(void)
{
    struct sockaddr_in address = { .sin_family = AF_INET };
    socklen_t size = sizeof address;

    listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(bind(listener, (struct sockaddr *)&address, size) == 0 && listen(listener, 4) == 0);
    CHECK(getsockname(listener, (struct sockaddr *)&address, &size) == 0);
    port = ntohs(address.sin_port);
}

static void send_all(void *arg)
{
    size_t done = 0;
    ssize_t n;

    (void)arg;
    while (done < BIG && (n = send(visitor, to_us + done, BIG - done, MSG_NOSIGNAL)) > 0)
        done += (size_t)n;
    CHECK(done == BIG);
    CHECK(shutdown(visitor, SHUT_WR) == 0);
    atomic_store(&sent, true);
}

static void receive_all(void *arg)
{
    size_t done = 0;
    ssize_t n;

    (void)arg;
    while (done < BIG && (n = recv(visitor, at_server + done, BIG - done, 0)) > 0)
        done += (size_t)n;
    CHECK(done == BIG && memcmp(at_server, to_server, BIG) == 0);
    atomic_store(&received, true);
}

/* ---- Our side ---- */

static Stream *stream;
static atomic_bool written;

static void write_all(void *arg)
{
    size_t done;

    (void)arg;
    CHECK(stream_write(stream, to_server, BIG, &done, SOON_MS) == OK && done == BIG);
    atomic_store(&written, true);
}

static const char *path_to(const char *host, uint16_t to)
{
    static char path[60];

    snprintf(path, sizeof path, "/net/tcp/%s:%u", host, to);
    return path;
}

/* To the server at this address. */
static void visit(const char *host)
{
    Error e = stream_open(path_to(host, port), OPEN_WRITE, &stream, SOON_MS);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    visitor = accept(listener, NULL, NULL);
    CHECK(visitor >= 0);
}

static void test_both_ways(void)
{
    size_t done = 0, got;
    Error e;

    visit("localhost");
    for (size_t i = 0; i < BIG; i++) {
        to_server[i] = (uint8_t)(i * 13 + i / 4096);
        to_us[i] = (uint8_t)(i * 7 + i / 5000);
    }
    CHECK(thread_create("send", send_all, NULL, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("receive", receive_all, NULL, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("write", write_all, NULL, STACK, PRIORITY_NORMAL));
    /* Each wait leaves a byte in the kernel, which the read must give in its place. */
    while (done < BIG) {
        StreamWait wait = { .stream = stream, .wanted = WAIT_READ };

        e = stream_wait(&wait, 1, SOON_MS);
        if (e == OK)
            e = stream_read(stream, at_us + done, BIG - done, &got, 0);
        if (e != OK)
            break;
        done += got;
    }
    CHECK(done == BIG && memcmp(at_us, to_us, BIG) == 0);
    CHECK(stream_read(stream, at_us, 1, &got, SOON_MS) == ERROR_STREAM_END);
    WAIT_SOON(atomic_load(&written) && atomic_load(&received) && atomic_load(&sent));
    CHECK(atomic_load(&written) && atomic_load(&received) && atomic_load(&sent));
    CHECK(stream_close(stream) == OK);
    close(visitor);
}

static void test_refused(void)
{
    Stream *s;

    visit("127.0.0.1");
    close(listener); /* nobody listens there any more */
    CHECK(stream_open(path_to("127.0.0.1", port), OPEN_WRITE, &s, SOON_MS) == ERROR_NETWORK_REFUSED);
    CHECK(!s);
    close(visitor);
    CHECK(stream_close(stream) == OK);
}

/* The address of this PC on its network, or false: it has none. */
static bool own_address(char text[INET_ADDRSTRLEN])
{
    NetworkInterface list[2];
    unsigned count;

    CHECK(network_driver.interfaces(NULL, list, 2, &count) == OK);
    const uint8_t *bytes = list[NETWORK_ETHERNET].address.bytes;
    return bytes[0] != 0 && bytes[0] != 127 && inet_ntop(AF_INET, bytes, text, INET_ADDRSTRLEN);
}

/* It breaks what is outside this PC. That is so for its own address too, which leads nowhere else. */
static void test_disconnected(void)
{
    char host[INET_ADDRSTRLEN], text[10];
    Stream *s;

    listen_on_linux();
    if (own_address(host)) {
        visit(host);
        CHECK(send(visitor, "hello", 5, MSG_NOSIGNAL) == 5);
        CHECK(stream_read(stream, text, 1, NULL, SOON_MS) == OK && text[0] == 'h');
        network_set_connected(NETWORK_ETHERNET, false);
        Error e;
        while ((e = stream_read(stream, text, 1, NULL, SOON_MS)) == OK) /* what had arrived may still come */
            ;
        CHECK(e == ERROR_NETWORK_CONNECTION_LOST);
        CHECK(stream_write(stream, "x", 1, NULL, SOON_MS) == ERROR_NETWORK_CONNECTION_LOST);
        CHECK(stream_open(path_to(host, port), OPEN_WRITE, &s, SOON_MS) == ERROR_NETWORK_NONE);
        CHECK(stream_close(stream) == OK);
        close(visitor);
    } else {
        test_print("this PC has no network: only part of the test\n");
        network_set_connected(NETWORK_ETHERNET, false);
    }
    CHECK(stream_open("/net/tcp/example.com:80", OPEN_WRITE, &s, SOON_MS) == ERROR_NETWORK_NONE);
    visit("127.0.0.1"); /* that one needs no network */
    CHECK(stream_close(stream) == OK);
    close(visitor);
    network_set_connected(NETWORK_ETHERNET, true);
    close(listener);
}

void kernel_main(void)
{
    network_init(0);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    listen_on_linux();
    test_both_ways();
    test_refused();
    test_disconnected();
    drivers_stop();
    test_end();
}

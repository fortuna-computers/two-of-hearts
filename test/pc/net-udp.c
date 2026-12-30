/* /net/udp with the emulator's network, against sockets of Linux on this PC. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "driver.h"
#include "module.h"
#include "pc.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define MESSAGES 1000 /* each way */
#define LARGEST 65507
#define SOON_MS (SOON_US / 1000)

static Driver *const drivers[] = { &network_driver.common, NULL };
static char sent[LARGEST], got_there[LARGEST], got_here[LARGEST];

/* A socket of Linux, whose receives have a limit, and its port. */
static int open_socket(uint16_t *port)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    const struct timeval limit = { .tv_sec = SOON_US / 1000000 };
    socklen_t size = sizeof address;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    CHECK(bind(fd, (struct sockaddr *)&address, size) == 0);
    CHECK(getsockname(fd, (struct sockaddr *)&address, &size) == 0);
    CHECK(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit) == 0);
    *port = ntohs(address.sin_port);
    return fd;
}

static Stream *open_now(const char *path)
{
    Stream *s;
    Error e = stream_open(path, OPEN_WRITE, &s, SOON_MS);

    CHECK(e == OK);
    if (e != OK)
        test_end();
    return s;
}

/* Of many sizes; the last is the largest. */
static size_t size_of(int number)
{
    return number == MESSAGES - 1 ? LARGEST : (size_t)(number * 37) % 3000;
}

/* Each message goes to Linux, which sends it back. Now and then a stranger sends one too. */
static void test_client(void)
{
    char path[60];
    struct sockaddr_in from;
    uint16_t port, other;
    size_t got;
    int fd = open_socket(&port), stranger = open_socket(&other);

    snprintf(path, sizeof path, "/net/udp/localhost:%u", port);
    Stream *s = open_now(path);
    for (int i = 0; i < MESSAGES; i++) {
        size_t size = size_of(i);
        socklen_t length = sizeof from;

        memset(sent, i, size);
        CHECK(stream_write(s, sent, size, NULL, SOON_MS) == OK);
        CHECK(recvfrom(fd, got_there, LARGEST, 0, (struct sockaddr *)&from, &length) == (ssize_t)size);
        CHECK(memcmp(sent, got_there, size) == 0);
        if (i % 100 == 0)
            CHECK(sendto(stranger, "fake", 4, 0, (struct sockaddr *)&from, length) == 4);
        CHECK(sendto(fd, got_there, size, 0, (struct sockaddr *)&from, length) == (ssize_t)size);
        CHECK(stream_read(s, got_here, LARGEST, &got, SOON_MS) == OK && got == size);
        CHECK(memcmp(sent, got_here, size) == 0);
    }
    CHECK(stream_close(s) == OK);
    close(fd);
    close(stranger);
}

static void test_server(uint16_t server_port)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(server_port),
                                   .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    char path[60], answer[60 + SENDER_SIZE], sender[SENDER_SIZE], expected[40];
    uint16_t ports[2];
    int fds[2] = { open_socket(&ports[0]), open_socket(&ports[1]) };
    size_t got;

    snprintf(path, sizeof path, "/net/udp/server/%u", server_port);
    Stream *server = open_now(path);
    for (int i = 0; i < MESSAGES; i++) {
        size_t size = size_of(i);
        int fd = fds[i % 2];

        memset(sent, i, size);
        CHECK(sendto(fd, sent, size, 0, (struct sockaddr *)&address, sizeof address) == (ssize_t)size);
        CHECK(stream_read_from(server, got_here, LARGEST, &got, sender, sizeof sender, SOON_MS) == OK);
        CHECK(got == size && memcmp(sent, got_here, size) == 0);
        snprintf(expected, sizeof expected, "127.0.0.1:%u", ports[i % 2]);
        CHECK(strcmp(sender, expected) == 0);
        snprintf(answer, sizeof answer, "%s/%s", path, sender);
        Stream *s = open_now(answer);
        CHECK(stream_write(s, got_here, got, NULL, SOON_MS) == OK && stream_close(s) == OK);
        CHECK(recv(fd, got_there, LARGEST, 0) == (ssize_t)size && memcmp(sent, got_there, size) == 0);
    }
    CHECK(stream_close(server) == OK);
    close(fds[0]);
    close(fds[1]);
}

void kernel_main(void)
{
    uint16_t random;

    random_bytes(&random, sizeof random);
    network_init(0);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    test_client();
    test_server((uint16_t)(10000 + random % 20000));
    drivers_stop();
    test_end();
}

/* /net/tcp/server with the emulator's network: many clients of Linux at once, on this PC, against one server that
 * waits for all of them together. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "driver.h"
#include "module.h"
#include "pc.h"
#include "resolver.h"
#include "database.h"
#include "stream.h"
#include "test.h"

#define CLIENTS 20
#define PIECE 4096
#define PIECES 25 /* 100 KB for each client */
#define STACK 16384
#define SOON_MS (SOON_US / 1000)

static Driver *const drivers[] = { &network_driver.common, NULL };
static unsigned offset;
static atomic_int clients_right;

/* ---- The clients, of Linux ---- */

static bool receive_piece(int fd, uint8_t *to)
{
    size_t done = 0;
    ssize_t n;

    while (done < PIECE && (n = recv(fd, to + done, PIECE - done, 0)) > 0)
        done += (size_t)n;
    return done == PIECE;
}

static void run_client(void *arg)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons((uint16_t)(80 + offset)),
                                   .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int number = (int)(intptr_t)arg, fd = socket(AF_INET, SOCK_STREAM, 0);
    uint8_t piece[PIECE], back[PIECE];
    bool right = connect(fd, (struct sockaddr *)&address, sizeof address) == 0;

    for (int i = 0; i < PIECES && right; i++) {
        for (int k = 0; k < PIECE; k++)
            piece[k] = (uint8_t)(number * 31 + i * 7 + k);
        right = send(fd, piece, PIECE, MSG_NOSIGNAL) == PIECE && receive_piece(fd, back) &&
                memcmp(piece, back, PIECE) == 0;
    }
    shutdown(fd, SHUT_WR);
    right = right && recv(fd, back, 1, 0) == 0; /* the server closes after our end */
    close(fd);
    if (right)
        atomic_fetch_add(&clients_right, 1);
}

/* ---- The server ---- */

static Stream *open_visitor(Stream *server)
{
    char message[100], path[120];
    size_t got;
    Stream *visitor;

    CHECK(stream_read(server, message, sizeof message - 1, &got, 0) == OK);
    message[got] = '\0';
    CHECK(strncmp(message, "127.0.0.1:", 10) == 0 && strchr(message, ' '));
    snprintf(path, sizeof path, "%s/data", strchr(message, ' ') + 1);
    CHECK(stream_open(path, OPEN_WRITE, &visitor, 0) == OK);
    if (!visitor)
        test_end();
    return visitor;
}

/* Sends back what has come. False: that was the end. */
static bool echo(Stream *visitor)
{
    static char bytes[PIECE];
    size_t got;
    Error e = stream_read(visitor, bytes, sizeof bytes, &got, 0);

    CHECK(e == OK || e == ERROR_STREAM_END || e == ERROR_TIME_LIMIT);
    if (e == OK)
        CHECK(stream_write(visitor, bytes, got, NULL, SOON_MS) == OK);
    return e == OK || e == ERROR_TIME_LIMIT;
}

static void serve_all(Stream *server)
{
    StreamWait waits[1 + CLIENTS] = { { .stream = server, .wanted = WAIT_READ } };
    int open = 0, ended = 0;

    while (ended < CLIENTS) {
        Error e = stream_wait(waits, 1 + open, SOON_MS);

        CHECK(e == OK);
        if (e != OK)
            return;
        for (int i = open; i >= 1; i--)
            if (waits[i].ready && !echo(waits[i].stream)) {
                CHECK(stream_close(waits[i].stream) == OK);
                waits[i] = waits[open--];
                ended++;
            }
        if (waits[0].ready)
            waits[++open] = (StreamWait){ .stream = open_visitor(server), .wanted = WAIT_READ };
    }
    CHECK(open == 0);
}

/* The port of a created server that got any free one. */
static void test_free_port(void)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    Database *db;
    Stream *server;
    int64_t port = 0;
    char byte;

    CHECK(db_open("/net/tcp/connections", OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK(db_set_empty(db, "free", DB_OBJECT) == OK && db_set_int(db, "free/port", 0) == OK);
    CHECK(db_close(db) == OK);
    CHECK(db_open("/net/tcp/connections/free/settings", OPEN_READ, &db, NULL, 0) == OK);
    CHECK(db_get_int(db, "port", &port) == OK && port > 1023);
    CHECK(db_close(db) == OK);
    CHECK(stream_open("/net/tcp/connections/free/data", OPEN_READ, &server, 0) == OK);

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    address.sin_port = htons((uint16_t)port);
    CHECK(connect(fd, (struct sockaddr *)&address, sizeof address) == 0);
    StreamWait wait = { .stream = server, .wanted = WAIT_READ };
    CHECK(stream_wait(&wait, 1, SOON_MS) == OK);
    Stream *visitor = open_visitor(server);
    CHECK(stream_write(visitor, "x", 1, NULL, SOON_MS) == OK && stream_close(visitor) == OK);
    CHECK(recv(fd, &byte, 1, 0) == 1 && byte == 'x' && recv(fd, &byte, 1, 0) == 0);
    close(fd);
    CHECK(stream_close(server) == OK);
}

/* Creates an entry with what is given: `to` can be NULL, for a server. */
static void create(const char *name, const char *from, const char *to)
{
    char key[20];
    Database *db;

    CHECK(db_open("/net/tcp/connections", OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK(db_set_empty(db, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/from", name);
    CHECK(db_set_text(db, key, from) == OK);
    snprintf(key, sizeof key, "%s/to", name);
    CHECK(!to || db_set_text(db, key, to) == OK);
    CHECK(db_close(db) == OK);
}

/* Whether Linux reaches the port at this address of the PC. */
static bool reaches(const char *text, uint16_t port)
{
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons(port),
                                   .sin_addr.s_addr = inet_addr(text) };
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    bool right = connect(fd, (struct sockaddr *)&address, sizeof address) == 0;

    close(fd);
    return right;
}

/* A server at one address, and a connection to it with a port of its own. */
static void test_from(void)
{
    char message[100];
    size_t got;
    Stream *server, *client;

    create("local", "127.0.0.1:81", NULL);
    CHECK(stream_open("/net/tcp/connections/local/data", OPEN_READ, &server, 0) == OK);
    CHECK(!reaches("127.0.0.2", (uint16_t)(81 + offset)));
    create("client", "127.0.0.1:700", "localhost:81");
    CHECK(stream_open("/net/tcp/connections/client/data", OPEN_WRITE, &client, 0) == OK);
    CHECK(stream_read(server, message, sizeof message - 1, &got, SOON_MS) == OK);
    message[got] = '\0';
    CHECK(strncmp(message, "127.0.0.1:700 ", 14) == 0);
    CHECK(reaches("127.0.0.1", (uint16_t)(81 + offset)));
    CHECK(stream_close(client) == OK && stream_close(server) == OK);

    /* A server at all addresses is reached at the other one too. */
    create("all", "0.0.0.0:82", NULL);
    CHECK(reaches("127.0.0.2", (uint16_t)(82 + offset)));
    CHECK(stream_open("/net/tcp/connections/all/data", OPEN_READ, &server, 0) == OK);
    CHECK(stream_close(server) == OK);
}

void kernel_main(void)
{
    uint16_t random;
    Stream *server;

    random_bytes(&random, sizeof random);
    offset = 10000 + random % 20000;
    network_init(offset);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    CHECK(stream_open("/net/tcp/server/80", OPEN_READ, &server, 0) == OK);
    if (!server)
        test_end();
    CHECK(stream_open("/net/tcp/server/80", OPEN_READ, &(Stream *){ NULL }, 0) == ERROR_NETWORK_PORT_IN_USE);
    for (int i = 0; i < CLIENTS; i++)
        CHECK(thread_create("client", run_client, (void *)(intptr_t)i, STACK, PRIORITY_NORMAL));
    serve_all(server);
    WAIT_SOON(atomic_load(&clients_right) == CLIENTS);
    CHECK(atomic_load(&clients_right) == CLIENTS);
    CHECK(stream_close(server) == OK);
    test_free_port();
    test_from();
    drivers_stop();
    test_end();
}

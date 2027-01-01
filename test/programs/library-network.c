/* base2h, the network, by a program that uses the library. test/kernel/library-network.c starts it with the computer's
 * own network, where it talks to itself by 127.0.0.1, and library-network-fake.c with a false one. The first argument
 * is a letter that says which test. Returns 0, or the line of the first thing that wasn't as it should, which it also
 * logs. */
#define _DEFAULT_SOURCE /* stpcpy */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#include "base2h/error-words.c" /* hidden in the library */

#define LIMIT_MS 20000
#define TCP_ALL "/net/tcp/connections"
#define UDP_ALL "/net/udp/connections"
#define HERE "127.0.0.1"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

/* ---- Short forms ---- */

/* How many entries this folder has; name gets that of the last one. */
static int entries_in(const char *all, char name[32])
{
    int count = 0;
    Database *db;
    Keys *keys;
    char text[32];

    if (res2h_db_open(all, OPEN_READ, &db, NULL, 0) != OK)
        return -1;
    if (res2h_db_keys_start(db, "", &keys) == OK) {
        DbValue value = { .text = text, .text_size = sizeof text };

        while (res2h_db_keys_next(keys, name, 32, &value) == OK)
            count++;
        res2h_db_keys_end(keys);
    }
    res2h_db_close(db);
    return count;
}

static bool nothing_left(void)
{
    char name[32];

    return entries_in(TCP_ALL, name) == 0 && entries_in(UDP_ALL, name) == 0;
}

/* A port that nobody has now: the kernel chooses it for an entry of our own, which goes again. */
static uint16_t free_port(const char *all)
{
    char path[64];
    int64_t port = 0;
    Database *db;

    if (res2h_db_open(all, OPEN_WRITE, &db, NULL, 0) != OK)
        return 0;
    res2h_db_set_empty(db, "probe", DB_OBJECT);
    res2h_db_set_int(db, "probe/port", 0);
    if (res2h_db_close(db) != OK)
        return 0;
    strcpy(stpcpy(path, all), "/probe/settings");
    if (res2h_db_open(path, OPEN_READ, &db, NULL, 0) == OK) {
        res2h_db_get_int(db, "port", &port);
        res2h_db_close(db);
    }
    strcpy(stpcpy(path, all), "/probe");
    res2h_remove(path);
    return (uint16_t)port;
}

/* Again if another program of the computer took the port meanwhile. */
static B2hServer *serve(const char *address, uint16_t *port)
{
    B2hServer *server = NULL;
    Error e = ERROR_NETWORK_PORT_IN_USE;

    for (int i = 0; i < 10 && e == ERROR_NETWORK_PORT_IN_USE; i++) {
        *port = free_port(TCP_ALL);
        e = b2h_network_serve(address, *port, &server);
    }
    return server;
}

static B2hUdp *open_udp(uint16_t *port)
{
    B2hUdp *udp = NULL;
    Error e = ERROR_NETWORK_PORT_IN_USE;

    for (int i = 0; i < 10 && e == ERROR_NETWORK_PORT_IN_USE; i++) {
        *port = free_port(UDP_ALL);
        e = b2h_udp_open(*port, &udp);
    }
    return udp;
}

static bool is(const B2hAddress *address, const char *text, uint16_t port)
{
    return strcmp(address->address, text) == 0 && address->port == port;
}

static bool state_is(B2hConnection *c, B2hConnectionState state)
{
    B2hConnectionInfo info;

    return b2h_network_info(c, &info) == OK && info.state == state && (state == B2H_FAILED || info.error == OK);
}

static bool sends(B2hConnection *c, const char *text)
{
    size_t sent;

    return b2h_network_send(c, text, strlen(text), &sent, LIMIT_MS) == OK && sent == strlen(text);
}

static bool receives(B2hConnection *c, const char *text)
{
    char byte;

    for (; *text; text++)
        if (b2h_network_receive(c, &byte, 1, NULL, LIMIT_MS) != OK || byte != *text)
            return false;
    return true;
}

static bool ends(B2hConnection *c)
{
    char byte;

    return b2h_network_receive(c, &byte, 1, NULL, LIMIT_MS) == ERROR_STREAM_END;
}

static bool waits(Handle *handle, WaitFor wanted, uint32_t limit_ms)
{
    Wait wait = { .handle = handle, .wanted = wanted };

    return res2h_wait(&wait, 1, limit_ms) == OK && wait.ready;
}

/* ---- Errors ---- */

static int error_words(void)
{
    static const Error network[] = {
        ERROR_BAD_REQUEST, ERROR_NO_MEMORY, ERROR_GONE, ERROR_TIME_LIMIT, ERROR_NETWORK_PORT_IN_USE,
        ERROR_NETWORK_REFUSED, ERROR_NETWORK_NOT_FOUND, ERROR_NETWORK_UNREACHABLE, ERROR_NETWORK_CONNECTION_LOST,
        ERROR_NETWORK_NONE, ERROR_WIFI_WRONG_PASSWORD, ERROR_WIFI_NOT_IN_RANGE, ERROR_NO_LIBRARY,
    };

    for (size_t i = 0; i < sizeof network / sizeof network[0]; i++)
        NEED(error_from_words(res2h_error_text(network[i])) == network[i]);
    NEED(error_from_words("") == ERROR_GONE && error_from_words("unknown error") == ERROR_GONE);
    NEED(error_from_words("connection") == ERROR_GONE);
    return 0;
}

/* ---- Connections, over 127.0.0.1 ---- */

static int refused_addresses(void)
{
    static char text[400];
    B2hConnection *c = (B2hConnection *)text;
    B2hServer *server = (B2hServer *)text;

    NEED(b2h_network_connect(NULL, 80, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    NEED(b2h_network_connect("", 80, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    NEED(b2h_network_connect(HERE, 0, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    NEED(b2h_network_connect("[::1]", 80, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    NEED(b2h_network_connect("::1::", 80, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    NEED(b2h_network_connect("a b", 80, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    NEED(b2h_network_connect("a/b", 80, &c, LIMIT_MS) == ERROR_BAD_REQUEST && !c);
    for (size_t length = 250; length < sizeof text; length++) {
        memset(text, 'a', length);
        if (length > 253) /* or it is a name, which would be looked for */
            NEED(b2h_network_connect_start(text, 80, &c) == ERROR_BAD_REQUEST && !c);
    }
    NEED(b2h_network_serve(NULL, 0, &server) == ERROR_BAD_REQUEST && !server);
    NEED(b2h_network_serve("example.com", 4000, &server) == ERROR_BAD_REQUEST && !server);
    NEED(b2h_network_serve("192.0.2.1", 4000, &server) == ERROR_BAD_REQUEST && !server);
    b2h_network_close(NULL);
    b2h_network_serve_end(NULL);
    b2h_udp_close(NULL);
    NEED(nothing_left());
    return 0;
}

/* Both ways to connect, to a server at `at`, by the address `to`. */
static int connect_both_ways(const char *at, const char *to, const char *numbers)
{
    uint16_t port;
    B2hServer *server = serve(at, &port);
    B2hConnection *mine, *visitor;
    B2hConnectionInfo one, other;

    NEED(server && b2h_network_visitor(server, &visitor, 0) == ERROR_TIME_LIMIT && !visitor);
    NEED(b2h_network_visitor(server, &visitor, 20) == ERROR_TIME_LIMIT && !visitor);
    for (int way = 0; way < 2; way++) {
        if (way == 0) {
            NEED(b2h_network_connect(to, port, &mine, LIMIT_MS) == OK);
        } else {
            NEED(b2h_network_connect_start(to, port, &mine) == OK);
            NEED(waits(b2h_network_handle(mine), WAIT_WRITE, LIMIT_MS));
        }
        NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK);
        NEED(b2h_network_info(mine, &one) == OK && b2h_network_info(visitor, &other) == OK);
        NEED(one.state == B2H_OPEN && other.state == B2H_OPEN && one.error == OK && other.error == OK);
        NEED(is(&one.there, numbers, port) && is(&other.here, numbers, port));
        NEED(one.here.port != 0 && is(&one.here, numbers, other.there.port) && is(&other.there, numbers, one.here.port));
        NEED(sends(mine, "question") && receives(visitor, "question") && sends(visitor, "answer"));
        NEED(receives(mine, "answer"));
        b2h_network_close(mine);
        NEED(ends(visitor) && ends(visitor));
        b2h_network_close(visitor);
    }
    b2h_network_serve_end(server);
    NEED(nothing_left());
    return 0;
}

static int connects(void)
{
    uint16_t port = free_port(TCP_ALL);
    B2hConnection *c;
    B2hConnectionInfo info;
    int result;

    if ((result = refused_addresses()) || (result = connect_both_ways(NULL, HERE, HERE)) ||
        (result = connect_both_ways(HERE, "localhost", HERE)) || (result = connect_both_ways("localhost", HERE, HERE)))
        return result;

    NEED(b2h_network_connect(HERE, port, &c, LIMIT_MS) == ERROR_NETWORK_REFUSED && !c && nothing_left());
    NEED(b2h_network_connect_start(HERE, port, &c) == OK && waits(b2h_network_handle(c), WAIT_READ, LIMIT_MS));
    NEED(b2h_network_info(c, &info) == OK && info.state == B2H_FAILED && info.error == ERROR_NETWORK_REFUSED);
    NEED(is(&info.there, HERE, port) && is(&info.here, "", 0));
    NEED(b2h_network_send(c, "x", 1, NULL, LIMIT_MS) == ERROR_NETWORK_REFUSED);
    b2h_network_close(c);

    /* The drivers have no IPv6 yet. */
    B2hServer *server;

    NEED(b2h_network_connect("::1", port, &c, LIMIT_MS) == ERROR_NOT_SUPPORTED && !c);
    NEED(b2h_network_serve("::1", port, &server) == ERROR_NOT_SUPPORTED && !server);
    NEED(nothing_left());
    return 0;
}

/* ---- Much data, and the ends ---- */

#define MUCH 100000

static char piece[7000], back[5000];

static char letter(size_t i)
{
    return (char)('a' + i % 23);
}

/* One thread, so the limits pass all the time: what didn't go is sent later. */
static int carry(B2hConnection *from, B2hConnection *to)
{
    size_t sent = 0, received = 0, got;
    bool full = false;

    while (received < MUCH) {
        if (sent < MUCH) {
            size_t size = MUCH - sent < sizeof piece ? MUCH - sent : sizeof piece;

            for (size_t i = 0; i < size; i++)
                piece[i] = letter(sent + i);

            Error e = b2h_network_send(from, piece, size, &got, 1);

            NEED((e == OK && got == size) || (e == ERROR_TIME_LIMIT && got < size));
            full = full || e != OK;
            sent += got;
        }
        if (sent < MUCH && !full)
            continue; /* fills it first */

        Error e = b2h_network_receive(to, back, sizeof back, &got, 1);

        NEED(e == OK || (e == ERROR_TIME_LIMIT && got == 0));
        for (size_t i = 0; i < got; i++)
            NEED(back[i] == letter(received + i));
        received += got;
    }
    NEED(b2h_network_receive(to, back, 1, NULL, 0) == ERROR_TIME_LIMIT);
    return 0;
}

static bool setting(const char *entry, const char *key)
{
    char path[80];
    bool value = false;
    Database *db;

    strcpy(stpcpy(stpcpy(path, TCP_ALL "/"), entry), "/settings");
    if (res2h_db_open(path, OPEN_READ, &db, NULL, 0) != OK)
        return false;
    res2h_db_get_bool(db, key, &value);
    res2h_db_close(db);
    return value;
}

static int much(void)
{
    uint16_t port;
    B2hServer *server = serve(HERE, &port);
    B2hConnection *mine, *visitor;
    char name[32], path[64];
    int result;

    NEED(server && b2h_network_connect(HERE, port, &mine, LIMIT_MS) == OK);
    NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK);
    b2h_network_serve_end(server); /* both stay */
    if ((result = carry(mine, visitor)) || (result = carry(visitor, mine)))
        return result;

    NEED(b2h_network_end_sending(mine) == OK && b2h_network_end_sending(mine) == OK && ends(visitor));
    NEED(b2h_network_send(mine, "x", 1, NULL, 0) == ERROR_BAD_REQUEST);
    NEED(sends(visitor, "still") && receives(mine, "still") && state_is(mine, B2H_OPEN));
    b2h_network_close(visitor);
    NEED(ends(mine));

    /* Only this one is left, so its name is known. */
    NEED(entries_in(TCP_ALL, name) == 1 && name[0] == 'p');
    NEED(!setting(name, "keepalive") && !setting(name, "no_delay"));
    NEED(b2h_network_set_option(mine, B2H_KEEPALIVE, true) == OK && setting(name, "keepalive"));
    NEED(b2h_network_set_option(mine, B2H_NO_DELAY, true) == OK && setting(name, "no_delay"));
    NEED(b2h_network_set_option(mine, B2H_KEEPALIVE, false) == OK && !setting(name, "keepalive"));
    NEED(setting(name, "no_delay"));
    NEED(b2h_network_set_option(mine, (B2hNetworkOption)7, true) == ERROR_BAD_REQUEST);

    /* Somebody removes it. */
    strcpy(stpcpy(path, TCP_ALL "/"), name);
    NEED(res2h_remove(path) == OK && state_is(mine, B2H_ENDED));
    NEED(b2h_network_set_option(mine, B2H_KEEPALIVE, true) == ERROR_GONE);
    NEED(b2h_network_receive(mine, back, 1, NULL, LIMIT_MS) == ERROR_GONE);
    b2h_network_close(mine);
    NEED(nothing_left());
    return 0;
}

/* Removed before anything asked for its settings; and broken by the other side, which closes without reading. */
static int broken(void)
{
    uint16_t port;
    B2hServer *server = serve(NULL, &port);
    B2hConnection *mine, *visitor;
    char name[32], path[64];
    Error e;

    NEED(server && b2h_network_connect_start(HERE, port, &mine) == OK);
    NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK);
    b2h_network_serve_end(server);
    b2h_network_close(mine);
    NEED(entries_in(TCP_ALL, name) == 1);
    strcpy(stpcpy(path, TCP_ALL "/"), name);
    NEED(res2h_remove(path) == OK && state_is(visitor, B2H_ENDED));
    NEED(b2h_network_end_sending(visitor) == ERROR_GONE);
    b2h_network_close(visitor);

    server = serve(NULL, &port);
    NEED(server && b2h_network_connect(HERE, port, &mine, LIMIT_MS) == OK);
    NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK && sends(mine, "unread"));
    NEED(waits(b2h_network_handle(visitor), WAIT_READ, LIMIT_MS));
    b2h_network_close(visitor);
    e = b2h_network_receive(mine, back, 1, NULL, LIMIT_MS);
    NEED(e == ERROR_NETWORK_CONNECTION_LOST || e == ERROR_STREAM_END); /* it depends on the platform */
    if (e == ERROR_NETWORK_CONNECTION_LOST) {
        B2hConnectionInfo info;

        NEED(b2h_network_info(mine, &info) == OK && info.state == B2H_FAILED && info.error == e);
    }
    b2h_network_close(mine);
    b2h_network_serve_end(server);
    NEED(nothing_left());
    return 0;
}

/* ---- Servers ---- */

#define VISITORS 9 /* one more than the kernel lets wait */

static int serves(void)
{
    uint16_t port;
    B2hServer *server = serve(NULL, &port), *other;
    B2hConnection *mine[VISITORS], *visitor;
    bool seen[VISITORS] = { 0 };
    char byte;

    NEED(server && b2h_network_serve(NULL, port, &other) == ERROR_NETWORK_PORT_IN_USE && !other);
    NEED(b2h_network_serve(HERE, port, &other) == ERROR_NETWORK_PORT_IN_USE && !other);
    for (int i = 0; i < VISITORS; i++) {
        NEED(b2h_network_connect_start(HERE, port, &mine[i]) == OK);
        byte = (char)i;
        NEED(b2h_network_send(mine[i], &byte, 1, NULL, LIMIT_MS) == OK);
    }
    b2h_network_close(mine[3]); /* still comes, with what it had sent */
    mine[3] = NULL;
    for (int i = 0; i < VISITORS; i++) {
        NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK);
        NEED(b2h_network_receive(visitor, &byte, 1, NULL, LIMIT_MS) == OK);
        NEED((unsigned char)byte < VISITORS);
        NEED(!seen[(int)byte]);
        seen[(int)byte] = true;
        if (mine[(int)byte])
            NEED(sends(visitor, "ok") && receives(mine[(int)byte], "ok"));
        else
            NEED(ends(visitor));
        b2h_network_close(visitor);
        b2h_network_close(mine[(int)byte]);
    }
    NEED(b2h_network_visitor(server, &visitor, 0) == ERROR_TIME_LIMIT);
    b2h_network_serve_end(server);
    NEED(nothing_left());
    return 0;
}

/* Another program, here this one by another way, has the first visitor already. */
static int taken_visitor(void)
{
    uint16_t port;
    B2hServer *server = serve(NULL, &port);
    B2hConnection *first, *second, *visitor;
    Stream *taken = NULL;
    char name[32], path[64];

    NEED(server && b2h_network_connect(HERE, port, &first, LIMIT_MS) == OK);
    NEED(waits(b2h_network_serve_handle(server), WAIT_READ, LIMIT_MS));
    NEED(entries_in(TCP_ALL, name) == 3); /* the visitor's is the last, since it came last */
    strcpy(stpcpy(stpcpy(path, TCP_ALL "/"), name), "/data");
    NEED(name[0] != 'p' && res2h_stream_open(path, OPEN_WRITE, &taken, 0) == OK);
    NEED(b2h_network_visitor(server, &visitor, 20) == ERROR_TIME_LIMIT && !visitor);
    NEED(b2h_network_connect(HERE, port, &second, LIMIT_MS) == OK && sends(second, "second"));
    NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK && receives(visitor, "second"));
    b2h_network_close(visitor);
    b2h_network_close(second);
    b2h_network_close(first);
    b2h_network_serve_end(server);
    NEED(res2h_stream_close(taken) == OK && nothing_left());
    return 0;
}

/* ---- Interrupted ---- */

static int interruptions;

static void on_signal(void)
{
    interruptions++;
}

static char signals_path[40];
static Stream *own_signals;

static void send_signal(void *data)
{
    Stream *to;

    (void)data;
    sleep_ms(100); /* main waits by then, or is interrupted a little before, which the loop below allows */
    if (res2h_stream_open(signals_path, OPEN_WRITE, &to, 0) == OK) {
        res2h_stream_write(to, "hello", 5, NULL, LIMIT_MS);
        res2h_stream_close(to);
    }
}

static bool expect_signal(void)
{
    char digits[12];
    int at = sizeof digits - 1;

    digits[at] = '\0';
    for (int rest = process_own()->number; rest; rest /= 10)
        digits[--at] = (char)('0' + rest % 10);
    strcpy(stpcpy(stpcpy(signals_path, "/proc/"), digits + at), "/signals");
    return (own_signals || res2h_stream_open(signals_path, OPEN_READ, &own_signals, 0) == OK) &&
           process_on_signal(on_signal) == OK && thread_start("signal", send_signal, NULL, 0, &(int){ 0 }) == OK;
}

static bool forget_signal(void)
{
    char text[16];

    return process_on_signal(NULL) == OK && interruptions == 1 && !(interruptions = 0) &&
           res2h_stream_read(own_signals, text, sizeof text, NULL, 0) == OK;
}

static int interrupted(void)
{
    uint16_t port;
    B2hServer *server = serve(NULL, &port);
    B2hConnection *c;

    NEED(server && expect_signal());
    NEED(b2h_network_visitor(server, &c, FOREVER) == ERROR_INTERRUPTED && !c && forget_signal());
    NEED(b2h_network_connect(HERE, port, &c, LIMIT_MS) == OK); /* all goes on */
    b2h_network_close(c);
    b2h_network_serve_end(server);
    NEED(nothing_left());
    return 0;
}

/* ---- UDP ---- */

#define LARGEST 65507
#define PEERS 3
#define ROUNDS 30

static B2hAddress here(uint16_t port)
{
    return (B2hAddress){ .address = HERE, .port = port };
}

static int udp_messages(void)
{
    uint16_t port, ports[PEERS];
    B2hUdp *server = open_udp(&port), *peers[PEERS], *other = server;
    B2hAddress to = here(port), from;
    char text[16], *big = malloc(LARGEST + 1), *big_back = malloc(LARGEST);
    size_t got;

    NEED(server && big && big_back && b2h_udp_open(port, &other) == ERROR_NETWORK_PORT_IN_USE && !other);
    NEED(b2h_udp_receive(server, &from, text, sizeof text, &got, 0) == ERROR_TIME_LIMIT);
    for (int i = 0; i < PEERS; i++) {
        peers[i] = open_udp(&ports[i]);
        NEED(peers[i] && b2h_udp_send(peers[i], &to, "hello", 5, LIMIT_MS) == OK);
    }
    for (int i = 0; i < 2 * PEERS; i++) { /* each answer goes to who asked */
        int which = 0;

        NEED(b2h_udp_receive(server, &from, text, sizeof text, &got, LIMIT_MS) == OK && got == 5);
        while (which < PEERS && !is(&from, HERE, ports[which]))
            which++;
        NEED(which < PEERS && memcmp(text, "hello", 5) == 0);
        NEED(b2h_udp_send(server, &from, "back", 4, LIMIT_MS) == OK);
        NEED(b2h_udp_receive(peers[which], &from, text, sizeof text, &got, LIMIT_MS) == OK && got == 4);
        NEED(is(&from, HERE, port) && memcmp(text, "back", 4) == 0);
        if (i < PEERS)
            NEED(b2h_udp_send(peers[which], &to, "hello", 5, LIMIT_MS) == OK);
    }

    NEED(b2h_udp_send(peers[0], &to, "", 0, LIMIT_MS) == OK);
    NEED(b2h_udp_receive(server, NULL, text, sizeof text, &got, LIMIT_MS) == OK && got == 0);
    for (size_t i = 0; i < LARGEST; i++)
        big[i] = letter(i);
    NEED(b2h_udp_send(peers[0], &to, big, LARGEST + 1, LIMIT_MS) == ERROR_BAD_REQUEST);
    NEED(b2h_udp_send(peers[0], &to, big, LARGEST, LIMIT_MS) == OK);
    NEED(waits(b2h_udp_handle(server), WAIT_READ, LIMIT_MS));
    NEED(b2h_udp_receive(server, &from, text, sizeof text, &got, LIMIT_MS) == ERROR_STREAM_MESSAGE_TOO_LONG);
    NEED(got == LARGEST && b2h_udp_receive(server, &from, big_back, LARGEST, &got, LIMIT_MS) == OK);
    NEED(got == LARGEST && memcmp(big, big_back, LARGEST) == 0 && is(&from, HERE, ports[0]));

    static const char *const wrong[] = { "", "example.com", "1.2.3", "127.0.0.1/", "../x", "::1::" };

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        strcpy(to.address, wrong[i]);
        NEED(b2h_udp_send(server, &to, "x", 1, LIMIT_MS) == ERROR_BAD_REQUEST);
    }
    to = here(0);
    NEED(b2h_udp_send(server, &to, "x", 1, LIMIT_MS) == ERROR_BAD_REQUEST);
    to = here(ports[1]); /* after an error it still works */
    NEED(b2h_udp_send(server, &to, "x", 1, LIMIT_MS) == OK);
    NEED(b2h_udp_receive(peers[1], NULL, text, 1, NULL, LIMIT_MS) == OK && *text == 'x');

    for (int i = 0; i < PEERS; i++)
        b2h_udp_close(peers[i]);
    b2h_udp_close(server);
    free(big);
    free(big_back);

    /* Any free port; and one that somebody removes. */
    char name[32], path[64];

    NEED(b2h_udp_open(0, &server) == OK && entries_in(UDP_ALL, name) == 1);
    strcpy(stpcpy(path, UDP_ALL "/"), name);
    NEED(res2h_remove(path) == OK && b2h_udp_send(server, &to, "x", 1, 0) == ERROR_GONE);
    NEED(b2h_udp_receive(server, NULL, text, 1, NULL, LIMIT_MS) == ERROR_GONE);
    b2h_udp_close(server);
    NEED(nothing_left());
    return 0;
}

static B2hUdp *shared;
static int threads_done, threads_failed;

typedef struct {
    B2hUdp *udp;
    uint16_t port;
} Peer;

/* Sends through the shared one to the thread's own. */
static void talk(void *data)
{
    Peer *mine = data;
    B2hAddress to = here(mine->port);
    bool well = true;
    char byte;

    for (int i = 0; i < ROUNDS && well; i++) {
        char sent = (char)(mine->port + i);

        well = b2h_udp_send(shared, &to, &sent, 1, LIMIT_MS) == OK &&
               b2h_udp_receive(mine->udp, NULL, &byte, 1, NULL, LIMIT_MS) == OK && byte == sent;
    }
    if (!well)
        __atomic_add_fetch(&threads_failed, 1, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&threads_done, 1, __ATOMIC_SEQ_CST);
}

static int udp_threads(void)
{
    Peer peers[2];

    NEED(b2h_udp_open(0, &shared) == OK);
    for (int i = 0; i < 2; i++)
        NEED((peers[i].udp = open_udp(&peers[i].port)) != NULL);
    for (int i = 0; i < 2; i++)
        NEED(thread_start("talk", talk, &peers[i], 0, &(int){ 0 }) == OK);
    while (__atomic_load_n(&threads_done, __ATOMIC_SEQ_CST) < 2)
        sleep_ms(1);
    NEED(threads_failed == 0);
    for (int i = 0; i < 2; i++)
        b2h_udp_close(peers[i].udp);
    b2h_udp_close(shared);
    NEED(nothing_left());
    return 0;
}

/* ---- One wait for all ---- */

static int wait_for_all(void)
{
    uint16_t port, udp_port;
    B2hServer *server = serve(NULL, &port);
    B2hUdp *udp = open_udp(&udp_port), *peer;
    B2hConnection *one, *two, *one_visitor, *two_visitor, *three;
    B2hAddress to = here(udp_port);

    NEED(server && udp && b2h_udp_open(0, &peer) == OK);
    NEED(b2h_network_connect(HERE, port, &one, LIMIT_MS) == OK);
    NEED(b2h_network_visitor(server, &one_visitor, LIMIT_MS) == OK);
    NEED(b2h_network_connect(HERE, port, &two, LIMIT_MS) == OK);
    NEED(b2h_network_visitor(server, &two_visitor, LIMIT_MS) == OK);

    Wait all[] = {
        { b2h_network_serve_handle(server), WAIT_READ, false },
        { b2h_network_handle(one), WAIT_READ, false },
        { b2h_network_handle(two), WAIT_READ, false },
        { b2h_udp_handle(udp), WAIT_READ, false },
    };

    NEED(res2h_wait(all, 4, 10) == ERROR_TIME_LIMIT);
    NEED(b2h_udp_send(peer, &to, "x", 1, LIMIT_MS) == OK && res2h_wait(all, 4, LIMIT_MS) == OK);
    NEED(!all[0].ready && !all[1].ready && !all[2].ready && all[3].ready);
    NEED(b2h_udp_receive(udp, NULL, back, 1, NULL, 0) == OK);
    NEED(sends(two_visitor, "x") && res2h_wait(all, 4, LIMIT_MS) == OK);
    NEED(!all[0].ready && !all[1].ready && all[2].ready && !all[3].ready && receives(two, "x"));
    NEED(sends(one_visitor, "x") && res2h_wait(all, 4, LIMIT_MS) == OK);
    NEED(!all[0].ready && all[1].ready && !all[2].ready && !all[3].ready && receives(one, "x"));
    NEED(b2h_network_connect(HERE, port, &three, LIMIT_MS) == OK && res2h_wait(all, 4, LIMIT_MS) == OK);
    NEED(all[0].ready && !all[1].ready && !all[2].ready && !all[3].ready);
    b2h_network_serve_end(server); /* with a visitor that nobody took */
    NEED(waits(b2h_network_handle(three), WAIT_READ, LIMIT_MS));

    B2hConnection *const opened[] = { one, two, three, one_visitor, two_visitor };

    for (int i = 0; i < 5; i++)
        b2h_network_close(opened[i]);
    b2h_udp_close(peer);
    b2h_udp_close(udp);
    NEED(nothing_left());
    return 0;
}

/* ---- With the false network: what its addresses do is in test/kernel/network-driver.h ---- */

static int fake_connects(void)
{
    B2hConnection *c;
    B2hConnectionInfo info;

    NEED(b2h_network_connect("10.0.0.4", 80, &c, 50) == ERROR_TIME_LIMIT && !c && nothing_left());
    NEED(b2h_network_connect("10.0.0.4", 80, &c, 0) == ERROR_TIME_LIMIT && !c && nothing_left());
    NEED(b2h_network_connect("10.0.0.3", 80, &c, LIMIT_MS) == ERROR_NETWORK_UNREACHABLE && !c && nothing_left());
    NEED(b2h_network_connect("missing", 80, &c, LIMIT_MS) == ERROR_NETWORK_NOT_FOUND && !c && nothing_left());
    NEED(b2h_network_connect("two", 80, &c, LIMIT_MS) == OK); /* the first address refuses */
    NEED(b2h_network_info(c, &info) == OK && is(&info.there, "10.0.0.1", 80) && is(&info.here, "10.0.0.100", 5000));
    b2h_network_close(c);

    NEED(b2h_network_connect("fd00::1", 65535, &c, LIMIT_MS) == OK);
    NEED(b2h_network_info(c, &info) == OK && info.state == B2H_OPEN && is(&info.there, "fd00::1", 65535));
    NEED(sends(c, "echo") && receives(c, "echo"));
    b2h_network_close(c);

    /* While it connects, options are only remembered. */
    NEED(b2h_network_connect_start("10.0.0.4", 80, &c) == OK && b2h_network_set_option(c, B2H_KEEPALIVE, true) == OK);
    for (int i = 0; i < 1000 && b2h_network_info(c, &info) == OK && info.there.port == 0; i++)
        sleep_ms(1);
    NEED(info.state == B2H_CONNECTING && info.error == OK && is(&info.there, "10.0.0.4", 80) && is(&info.here, "", 0));
    NEED(b2h_network_send(c, "x", 1, NULL, 10) == ERROR_TIME_LIMIT);
    b2h_network_close(c);
    NEED(nothing_left());

    NEED(expect_signal() && b2h_network_connect("10.0.0.4", 80, &c, FOREVER) == ERROR_INTERRUPTED && !c);
    NEED(forget_signal() && nothing_left());
    return 0;
}

static int fake_names(void)
{
    B2hAddress list[4];
    int count = -1;

    NEED(b2h_network_addresses("mixed", list, 4, &count, LIMIT_MS) == OK && count == 3);
    bool v6_last = is(&list[2], "fd00::1", 0);
    NEED(v6_last && is(&list[0], "10.0.0.2", 0) && is(&list[1], "10.0.0.3", 0));
    strcpy(list[2].address, "before");
    NEED(b2h_network_addresses("mixed", list, 2, &count, LIMIT_MS) == OK && count == 2);
    NEED(is(&list[1], "10.0.0.3", 0) && strcmp(list[2].address, "before") == 0);
    NEED(b2h_network_addresses("mixed", list, 0, &count, LIMIT_MS) == OK && count == 0);
    NEED(b2h_network_addresses("one", list, 4, &count, LIMIT_MS) == OK && count == 1 && is(&list[0], "10.0.0.1", 0));
    NEED(b2h_network_addresses("localhost", list, 4, &count, 0) == OK && count == 1 && is(&list[0], HERE, 0));
    NEED(b2h_network_addresses("missing", list, 4, &count, LIMIT_MS) == ERROR_NETWORK_NOT_FOUND && count == 0);
    NEED(b2h_network_addresses("silent", list, 4, &count, 20) == ERROR_TIME_LIMIT && count == 0);

    /* In numbers it is its own address. */
    NEED(b2h_network_addresses("10.0.0.255", list, 4, &count, 0) == OK && count == 1 && is(&list[0], "10.0.0.255", 0));
    NEED(b2h_network_addresses("fd00::12", list, 4, &count, 0) == OK && count == 1 && is(&list[0], "fd00::12", 0));
    NEED(b2h_network_addresses("10.0.0.1", list, 0, &count, 0) == OK && count == 0);

    static const char *const wrong[] = { "", ".", "..", "../settings", "one/addresses", "one:80", "[::1]", "a b" };

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        NEED(b2h_network_addresses(wrong[i], list, 4, &count, LIMIT_MS) == ERROR_BAD_REQUEST && count == 0);
    NEED(b2h_network_addresses(NULL, list, 4, &count, LIMIT_MS) == ERROR_BAD_REQUEST);
    /* Not addresses in numbers, so names that nobody knows. */
    NEED(b2h_network_addresses("10.0.0.256", list, 4, &count, 20) == ERROR_TIME_LIMIT);
    NEED(b2h_network_addresses("10.0.0", list, 4, &count, 20) == ERROR_TIME_LIMIT);
    NEED(b2h_network_addresses("10.0.0.01", list, 4, &count, 20) == ERROR_TIME_LIMIT);
    return 0;
}

/* The test sends a visitor, lets 30 s pass, sends another, and only then says so. */
static int fake_late(void)
{
    B2hServer *server;
    B2hConnection *visitor;
    B2hConnectionInfo info;
    Stream *go;

    NEED(res2h_stream_open("/shared/go", OPEN_READ, &go, 0) == OK && b2h_network_serve(NULL, 80, &server) == OK);
    LOG("waiting");
    NEED(res2h_stream_read(go, back, 1, NULL, FOREVER) == OK);
    NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK && b2h_network_info(visitor, &info) == OK);
    NEED(strcmp(info.there.address, "10.0.0.5") == 0 && info.there.port == 50001);
    b2h_network_close(visitor);
    NEED(b2h_network_visitor(server, &visitor, 0) == ERROR_TIME_LIMIT);
    b2h_network_serve_end(server);
    NEED(res2h_stream_close(go) == OK && nothing_left());
    return 0;
}

/* No driver at all. */
static int no_network(void)
{
    B2hConnection *c;
    B2hServer *server;
    B2hUdp *udp;

    NEED(b2h_network_connect("10.0.0.1", 80, &c, LIMIT_MS) == ERROR_NETWORK_NONE && !c);
    NEED(b2h_network_serve(NULL, 80, &server) == ERROR_NETWORK_NONE && !server);
    NEED(b2h_udp_open(80, &udp) == ERROR_NETWORK_NONE && !udp);
    NEED(nothing_left());
    return 0;
}

/* ---- Given to another program ---- */

#define PROGRAM "/tmp/library-network.prog"

static bool reads(Stream *s, void *to, size_t size)
{
    size_t at = 0, got;

    while (at < size) {
        if (res2h_stream_read(s, (char *)to + at, size - at, &got, LIMIT_MS) != OK)
            return false;
        at += got;
    }
    return true;
}

/* The second program: accepts a visitor and gives it to the first, at the path. It tells the first the port, and what
 * it saw of the visitor. */
static int giver(const char *path)
{
    uint16_t port;
    B2hServer *server = serve(NULL, &port);
    B2hConnection *visitor;
    B2hConnectionInfo info;

    NEED(server && res2h_stream_write(b2h_program_output(), &port, sizeof port, NULL, LIMIT_MS) == OK);
    NEED(b2h_network_visitor(server, &visitor, LIMIT_MS) == OK && b2h_network_info(visitor, &info) == OK);
    NEED(res2h_give(b2h_network_handle(visitor), path) == OK);
    b2h_network_close(visitor);
    b2h_network_serve_end(server);
    NEED(res2h_stream_write(b2h_program_output(), &info, sizeof info, NULL, LIMIT_MS) == OK);
    return 0;
}

static void in_own_shared(char path[128], const char *name)
{
    strcat(strcat(strcpy(path, b2h_process_shared()), "/"), name);
}

/* A visitor of the second program, taken when that one has closed it and ended. */
static int from_another(void)
{
    char path[128];
    Stream *output, *from;
    uint16_t port;
    int number;
    B2hEnd end;
    B2hConnection *mine, *visitor;
    B2hConnectionInfo there, here, client;

    in_own_shared(path, "visitor");
    const char *args[] = { "library-network", "G", path, NULL };

    NEED(b2h_pipe_create(&from, &output) == OK);
    NEED(b2h_process_start(PROGRAM, args, NULL, output, NULL, &number) == OK);
    NEED(res2h_stream_close(output) == OK);
    NEED(reads(from, &port, sizeof port) && b2h_network_connect(HERE, port, &mine, LIMIT_MS) == OK);
    NEED(reads(from, &there, sizeof there));
    NEED(b2h_process_wait(number, &end, LIMIT_MS) == OK && end.how == B2H_FINISHED && end.result == 0);
    NEED(res2h_stream_close(from) == OK);

    NEED(b2h_network_take(path, &visitor) == OK);
    NEED(b2h_network_info(visitor, &here) == OK && b2h_network_info(mine, &client) == OK);
    NEED(here.state == B2H_OPEN && is(&here.here, there.here.address, there.here.port));
    NEED(is(&here.there, there.there.address, there.there.port) && there.there.port == client.here.port);
    NEED(sends(mine, "question") && receives(visitor, "question"));
    NEED(sends(visitor, "answer") && receives(mine, "answer"));
    NEED(b2h_network_end_sending(visitor) == OK && ends(mine));
    b2h_network_close(visitor);
    b2h_network_close(mine);

    NEED(b2h_network_take(path, &visitor) == ERROR_FILE_NOT_FOUND && !visitor);
    NEED(nothing_left());
    return 0;
}

/* Puts what is at `from` in `path`, and closes it here. */
static bool give_stream(const char *from, unsigned how, const char *path)
{
    Stream *s;

    return res2h_stream_open(from, how, &s, LIMIT_MS) == OK && res2h_give(HANDLE(s), path) == OK &&
           res2h_stream_close(s) == OK;
}

static Error take_error(const char *path)
{
    B2hConnection *c = NULL;
    Error e = b2h_network_take(path, &c);

    if (e == OK)
        b2h_network_close(c);
    else if (c)
        return ERROR_TEST_FAILED;
    return e;
}

/* Given before it is connected; and what is no connection. */
static int given_here(void)
{
    char path[128], from[160], digits[8];
    uint16_t port;
    B2hServer *server = serve(HERE, &port);
    B2hConnection *mine, *taken, *visitor;

    in_own_shared(path, "given");
    NEED(server && b2h_network_connect_start(HERE, port, &mine) == OK);
    NEED(res2h_give(b2h_network_handle(mine), path) == OK);
    b2h_network_close(mine);
    NEED(b2h_network_take(path, &taken) == OK && waits(b2h_network_handle(taken), WAIT_WRITE, LIMIT_MS));
    NEED(state_is(taken, B2H_OPEN) && b2h_network_visitor(server, &visitor, LIMIT_MS) == OK);
    NEED(sends(taken, "one") && receives(visitor, "one") && sends(visitor, "two") && receives(taken, "two"));
    b2h_network_close(visitor);
    b2h_network_close(taken);

    /* The server's own stream can't be written, so it stays. */
    NEED(res2h_give(b2h_network_serve_handle(server), path) == OK);
    NEED(take_error(path) == ERROR_FILE_READ_ONLY && take_error(path) == ERROR_FILE_READ_ONLY);
    NEED(res2h_remove(path) == OK && take_error(path) == ERROR_FILE_NOT_FOUND);

    /* A connection by its short path is taken, and closed. */
    int at = sizeof digits - 1;

    digits[at] = '\0';
    for (unsigned rest = port; rest; rest /= 10)
        digits[--at] = (char)('0' + rest % 10);
    strcat(strcpy(from, "/net/tcp/" HERE ":"), digits + at);
    NEED(give_stream(from, OPEN_WRITE, path) && b2h_network_visitor(server, &visitor, LIMIT_MS) == OK);
    NEED(take_error(path) == ERROR_WRONG_TYPE && take_error(path) == ERROR_FILE_NOT_FOUND && ends(visitor));
    b2h_network_close(visitor);
    b2h_network_serve_end(server);

    /* Files, one with a path longer than any of a connection. */
    strcpy(from, "/tmp/network-given-");
    memset(from + strlen(from), 0, sizeof from - strlen(from));
    for (int length = 0; length < 2; length++) {
        NEED(give_stream(from, OPEN_WRITE | OPEN_CREATE, path));
        NEED(take_error(path) == ERROR_WRONG_TYPE && take_error(path) == ERROR_FILE_NOT_FOUND);
        NEED(res2h_remove(from) == OK);
        if (length == 0)
            memset(from + strlen(from), 'x', 80);
    }

    /* A database isn't a stream, so it stays. */
    Database *db;

    NEED(res2h_db_open("/tmp/network-given.toml", OPEN_WRITE | OPEN_CREATE, &db, NULL, 0) == OK);
    NEED(res2h_give(HANDLE(db), path) == OK && res2h_db_close(db) == OK);
    NEED(take_error(path) == ERROR_WRONG_TYPE && res2h_remove(path) == OK);
    NEED(res2h_remove("/tmp/network-given.toml") == OK);
    NEED(nothing_left());
    return 0;
}

static int given_away(void)
{
    int result = from_another();

    return result ? result : given_here();
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    LOG(""); /* before any other thread */
    switch (args[1][0]) {
    case 'e': return error_words();
    case 'c': return connects();
    case 'm': return much();
    case 'b': return broken();
    case 's': return serves();
    case 't': return taken_visitor();
    case 'i': return interrupted();
    case 'u': return udp_messages();
    case 'U': return udp_threads();
    case 'w': return wait_for_all();
    case 'g': return given_away();
    case 'G': return giver(args[2]);
    case 'C': return fake_connects();
    case 'N': return fake_names();
    case 'L': return fake_late();
    case '0': return no_network();
    }
    return -1;
}

/* /net/udp: clients, servers and answers, with a network of the test's own. */
#include "net-tests.h"

#include "module.h"
#include "net/internal.h"

#define ALL "/net/udp/connections"
#define ONE "/net/udp/10.0.0.1:53"  /* sends back what it gets */
#define FOUR "/net/udp/10.0.0.4:53" /* doesn't */
#define SERVER "/net/udp/server/5000"
#define LARGEST 65507
#define MOST 32
#define THREADS 3
#define ROUNDS 300 /* of each thread */

static char *big; /* LARGEST + 1 bytes, for what is sent; `back` for what comes */
static char *back;

/* ---- Short forms ---- */

#define OBJECT(name) { .action = DB_SET, .key = name, .value.type = DB_OBJECT }
#define TEXT(name, to) { .action = DB_SET, .key = name, .value = { .type = DB_TEXT, .text = to } }
#define INT(name, number) { .action = DB_SET, .key = name, .value = { .type = DB_INT, .integer = number } }
#define REMOVE(name) { .action = DB_REMOVE, .key = name }
#define UPDATE(...) update(ALL, (DbChange[]){ __VA_ARGS__, { 0 } })
#define UDP_SETTING(name, key, expected) CHECK(strcmp(setting(ALL "/" name "/settings", key), expected) == 0)

/* The time of net, which goes on only here. */
static _Atomic uint64_t now_us = 1000000;

static uint64_t give_time(void)
{
    return atomic_load(&now_us);
}

static void pass_seconds(unsigned seconds)
{
    atomic_fetch_add(&now_us, seconds * UINT64_C(1000000));
    net_wake();
}

static bool writes(Stream *s, const char *text)
{
    size_t written;

    return stream_write(s, text, strlen(text), &written, SOON_MS) == OK && written == strlen(text);
}

/* The next message is this one, from this sender. */
static bool hears(Stream *s, const char *expected, const char *from)
{
    char text[200], sender[SENDER_SIZE];
    size_t got;

    return stream_read_from(s, text, sizeof text, &got, sender, sizeof sender, SOON_MS) == OK &&
           got == strlen(expected) && memcmp(text, expected, got) == 0 && strcmp(sender, from) == 0;
}

static bool hears_nothing(Stream *s)
{
    char byte;

    return !is_ready(s, WAIT_READ, 0) && stream_read(s, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT;
}

/* The last message that left this port went to 10.0.0.<last>. */
static bool went_to(uint16_t port, uint8_t last, uint16_t to_port, size_t size)
{
    lock(&fake_lock);
    const NetworkConnection *c = find_udp(port);
    bool right = c->sent_to.bytes[3] == last && c->sent_to.port == to_port && c->sent_size == size;
    unlock(&fake_lock);
    return right;
}

/* The port of the last one that was opened. */
static uint16_t last_port(void)
{
    lock(&fake_lock);
    uint16_t port = last_fake->port;
    unlock(&fake_lock);
    return port;
}

/* The number in this field of the first one in the list of the part. */
static uint64_t first_value(const char *field)
{
    ValueData data[10];
    PartValue list;
    int number = 0;

    CHECK(part_value_find(part_find("net"), "connections", &list));
    while (list.row->item[number].name && strcmp(list.row->item[number].name, field) != 0)
        number++;
    CHECK(list.row->item[number].name && number < 10);
    CHECK(part_value_item(&list, 0, data, (size_t)number + 1) == ITEM_OK);
    return data[number].unsigned_number;
}

/* ---- Clients ---- */

static void test_client(void)
{
    char byte;
    Stream *s = open_now(ONE);

    CHECK(strcmp(names_in("/net/udp"), "connections server ") == 0);
    CHECK(strcmp(names_in(ALL), "1 ") == 0 && strcmp(names_in("/net/tcp/connections"), "") == 0);
    CHECK(strcmp(names_in(ALL "/1/settings"), "state from to address program ") == 0);
    UDP_SETTING("1", "state", "open");
    UDP_SETTING("1", "to", "10.0.0.1:53");
    UDP_SETTING("1", "address", "10.0.0.1:53");
    CHECK(strncmp(setting(ALL "/1/settings", "from"), "10.0.0.100:4", 12) == 0);
    CHECK(open_error(ALL "/1/data", OPEN_READ) == ERROR_IN_USE);
    CHECK(open_error(ALL "/1/settings", OPEN_READ) == OK);
    CHECK(is_ready(s, WAIT_WRITE, 0) && hears_nothing(s));

    /* Each message whole, and in its order. */
    CHECK(writes(s, "one") && writes(s, "") && writes(s, "three"));
    CHECK(is_ready(s, WAIT_READ, 0) && is_ready(s, WAIT_READ, 0));
    CHECK(hears(s, "one", "10.0.0.1:53") && hears(s, "", "10.0.0.1:53") && hears(s, "three", "10.0.0.1:53"));
    CHECK(hears_nothing(s));
    CHECK(first_value("sent") == 8 && first_value("received") == 8 && first_value("ignored") == 0);

    /* Strangers: another address, and another port of the same one. Who waits goes on waiting. */
    Call read = { .kind = DO_READ, .stream = s };
    start_waiting(&read);
    arrive_udp(last_port(), 9, 53, "fake", 4);
    arrive_udp(last_port(), 1, 54, "fake", 4);
    WAIT_SOON(first_value("ignored") == 2);
    CHECK(first_value("ignored") == 2 && !atomic_load(&read.over));
    arrive_udp(last_port(), 1, 53, "x", 1);
    CHECK(finish(&read) == OK && hears_nothing(s));
    CHECK(stream_close(s) == OK);

    s = open_now("/net/udp/two:53"); /* only its first address, which is 10.0.0.2 */
    UDP_SETTING("1", "address", "10.0.0.2:53");
    UDP_SETTING("1", "to", "two:53");
    CHECK(stream_close(s) == OK);
    s = open_now("/net/udp/10.0.0.3:53");
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_NETWORK_UNREACHABLE);
    CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT);
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

static void test_client_errors(void)
{
    CHECK(open_fails("/net/udp/missing:53", SOON_MS) == ERROR_NETWORK_NOT_FOUND);
    CHECK(open_fails("/net/udp/silent:53", 20) == ERROR_TIME_LIMIT);
    CHECK(open_fails("/net/udp/10.0.0.1", 0) == ERROR_FILE_BAD_NAME);
    CHECK(open_fails("/net/udp/10.0.0.1:0", 0) == ERROR_FILE_BAD_NAME);
    CHECK(open_fails("/net/udp/10.0.0.1:53/x", 0) == ERROR_FILE_NOT_FOUND);
    set_online(false);
    CHECK(open_fails(ONE, SOON_MS) == ERROR_NETWORK_NONE);
    set_online(true);
    check_nothing_left();
}

/* What is sent to everybody is answered by anyone. */
static void test_everybody(void)
{
    Stream *s = open_now("/net/udp/255.255.255.255:67");

    CHECK(writes(s, "who?") && went_to(last_port(), 255, 67, 4));
    arrive_udp(last_port(), 7, 67, "me", 2);
    arrive_udp(last_port(), 8, 1000, "and me", 6);
    CHECK(hears(s, "me", "10.0.0.7:67") && hears(s, "and me", "10.0.0.8:1000"));
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

static void test_sizes(void)
{
    static const size_t sizes[] = { 0, 1, 1472, LARGEST };
    Stream *s = open_now(ONE);
    size_t got;

    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        size_t size = sizes[i];

        CHECK(stream_write(s, big, size, &got, SOON_MS) == OK && got == size);
        if (size > 0) { /* it stays until the memory is enough */
            CHECK(stream_read(s, back, size - 1, &got, SOON_MS) == ERROR_STREAM_MESSAGE_TOO_LONG && got == size);
            CHECK(stream_read(s, NULL, 0, &got, 0) == ERROR_STREAM_MESSAGE_TOO_LONG && got == size);
            CHECK(is_ready(s, WAIT_READ, 0));
        }
        memset(back, 0, LARGEST);
        CHECK(stream_read(s, back, size, &got, SOON_MS) == OK && got == size && memcmp(back, big, size) == 0);
        CHECK(hears_nothing(s));
    }
    CHECK(stream_write(s, big, LARGEST + 1, &got, SOON_MS) == ERROR_BAD_REQUEST && got == 0);
    CHECK(hears_nothing(s));
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

/* ---- Created ones ---- */

static void test_created(void)
{
    char byte;

    CHECK(UPDATE(OBJECT("dns"), TEXT("dns/to", "one:53"), OBJECT("free"), INT("free/port", 0)) == OK);
    CHECK(strcmp(names_in(ALL), "dns free ") == 0);
    CHECK(UPDATE(OBJECT("dns"), INT("dns/port", 1)) == ERROR_FILE_EXISTS);
    CHECK(UPDATE(OBJECT("a"), INT("a/port", 1), TEXT("a/to", "one:1")) == ERROR_BAD_REQUEST);
    CHECK(update("/net/tcp/connections", (DbChange[]){ REMOVE("dns"), { 0 } }) == ERROR_FILE_NOT_FOUND);
    /* The same name in TCP is another one. */
    CHECK(update("/net/tcp/connections", (DbChange[]){ OBJECT("dns"), TEXT("dns/to", "one:80"), { 0 } }) == OK);
    CHECK(update("/net/tcp/connections", (DbChange[]){ REMOVE("dns"), { 0 } }) == OK);

    Stream *s = open_now(ALL "/dns/data"), *server = open_now(ALL "/free/data");
    CHECK(is_ready(s, WAIT_WRITE, SOON_MS) && writes(s, "hello") && hears(s, "hello", "10.0.0.1:53"));
    const char *port = setting(ALL "/free/settings", "port");
    CHECK(strlen(port) == 5 && port[0] == '4');
    unsigned number = 0;
    CHECK(sscanf(port, "%u", &number) == 1);
    char path[60];
    snprintf(path, sizeof path, "/net/udp/server/%u/10.0.0.4:9", number);
    Stream *answer = open_now(path);
    CHECK(writes(answer, "hi") && went_to((uint16_t)number, 4, 9, 2));
    CHECK(stream_close(answer) == OK);
    Database *settings = open_db(ALL "/dns/settings", OPEN_WRITE);
    CHECK(db_set_int(settings, "keepalive", 1) == ERROR_FILE_READ_ONLY && db_close(settings) == OK);

    /* Removed while somebody waits. */
    Call read = { .kind = DO_READ, .stream = s }, listen = { .kind = DO_READ, .stream = server };
    start_waiting(&read);
    start_waiting(&listen);
    CHECK(UPDATE(REMOVE("dns"), REMOVE("free")) == OK);
    CHECK(finish(&read) == ERROR_GONE && finish(&listen) == ERROR_GONE);
    CHECK(stream_close(s) == OK && stream_close(server) == OK);
    check_nothing_left();

    /* 30 s for the name, and for somebody to open it. */
    CHECK(UPDATE(OBJECT("a"), TEXT("a/to", "silent:53"), OBJECT("b"), TEXT("b/to", "one:53"), OBJECT("c"),
                 INT("c/port", 7)) == OK);
    s = open_now(ALL "/a/data");
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_TIME_LIMIT && !is_ready(s, WAIT_WRITE, 0));
    UDP_SETTING("a", "state", "connecting");
    pass_seconds(31);
    WAIT_SOON(strcmp(names_in(ALL), "a ") == 0);
    CHECK(strcmp(names_in(ALL), "a ") == 0);
    CHECK(stream_read(s, &byte, 1, NULL, SOON_MS) == ERROR_TIME_LIMIT);
    UDP_SETTING("a", "state", "failed");
    UDP_SETTING("a", "error", "took too long");
    CHECK(stream_close(s) == OK);
    check_nothing_left();
}

/* ---- Servers ---- */

static void test_server(void)
{
    Stream *server = open_now(SERVER);

    CHECK(open_fails(SERVER, 0) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(open_fails("/net/udp/server/0", 0) == ERROR_FILE_BAD_NAME);
    CHECK(strcmp(names_in("/net/udp/server"), "5000 ") == 0);
    CHECK(strcmp(names_in("/net/tcp/server"), "") == 0);
    CHECK(strcmp(names_in(ALL "/1/settings"), "state from port program ") == 0);
    UDP_SETTING("1", "from", "0.0.0.0:5000");
    UDP_SETTING("1", "state", "serving");
    UDP_SETTING("1", "port", "5000");
    CHECK(stream_write(server, "x", 1, NULL, 0) == ERROR_NOT_SUPPORTED);
    Stream *tcp = open_now("/net/tcp/server/5000"); /* another port, with the same number */
    CHECK(stream_close(tcp) == OK);

    CHECK(hears_nothing(server));
    arrive_udp(5000, 5, 100, "a", 1);
    arrive_udp(5000, 6, 200, "b", 1);
    arrive_udp(5000, 7, 300, "", 0);
    arrive_udp(5000, 5, 101, "c", 1);
    CHECK(hears(server, "a", "10.0.0.5:100") && hears(server, "b", "10.0.0.6:200") &&
          hears(server, "", "10.0.0.7:300") && hears(server, "c", "10.0.0.5:101") && hears_nothing(server));

    /* Answered in another order, two at once, and one twice. */
    Stream *c = open_now(SERVER "/10.0.0.5:101"), *a = open_now(SERVER "/10.0.0.5:100");
    Stream *b = open_now(SERVER "/10.0.0.6:200"), *again = open_now(SERVER "/10.0.0.6:200");
    CHECK(strcmp(names_in(ALL), "1 ") == 0 && part_value("connections_open") == 1);
    CHECK(writes(c, "cc") && went_to(5000, 5, 101, 2));
    CHECK(writes(a, "") && went_to(5000, 5, 100, 0));
    CHECK(writes(b, "bbb") && went_to(5000, 6, 200, 3));
    CHECK(writes(again, "b") && went_to(5000, 6, 200, 1));
    CHECK(stream_write(b, big, LARGEST, NULL, 0) == OK && went_to(5000, 6, 200, LARGEST));
    CHECK(stream_write(b, big, LARGEST + 1, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(stream_read(b, back, 1, NULL, 0) == ERROR_NOT_SUPPORTED);
    CHECK(stream_close(b) == OK && writes(again, "bb") && stream_close(again) == OK);

    Stream *everybody = open_now(SERVER "/255.255.255.255:68");
    CHECK(writes(everybody, "all") && went_to(5000, 255, 68, 3) && stream_close(everybody) == OK);

    CHECK(open_fails(SERVER "/one:53", 0) == ERROR_FILE_NOT_FOUND); /* only addresses */
    CHECK(open_fails(SERVER "/10.0.0.5", 0) == ERROR_FILE_NOT_FOUND);
    CHECK(open_fails(SERVER "/10.0.0.5:1/x", 0) == ERROR_FILE_NOT_FOUND);
    CHECK(open_fails("/net/udp/server/5001/10.0.0.5:100", 0) == ERROR_FILE_NOT_FOUND);
    CHECK(open_fails("/net/udp/server/005000/10.0.0.5:100", 0) == ERROR_FILE_NOT_FOUND);

    /* The server closes: its answers are over, also once somebody else has the port. */
    CHECK(stream_close(server) == OK);
    CHECK(stream_write(a, "x", 1, NULL, 0) == ERROR_GONE && is_ready(a, WAIT_WRITE, 0));
    CHECK(open_fails(SERVER "/10.0.0.5:100", 0) == ERROR_FILE_NOT_FOUND);
    server = open_now(SERVER);
    CHECK(stream_write(c, "x", 1, NULL, 0) == ERROR_GONE);
    CHECK(stream_close(a) == OK && stream_close(c) == OK && stream_close(server) == OK);
    check_nothing_left();
}

/* This side's address: of a client, and of a server. */
static void test_from(void)
{
    static const NetworkAddress own = { .bytes = { 10, 0, 0, 7 }, .port = 6000 };
    static const NetworkAddress local = { .bytes = { 127, 0, 0, 1 }, .port = 5000 };
    char byte;

    CHECK(UPDATE(OBJECT("a"), TEXT("a/to", "one:53"), TEXT("a/from", "10.0.0.7:6000")) == OK);
    Stream *s = open_now(ALL "/a/data");
    CHECK(is_ready(s, WAIT_WRITE, SOON_MS) && last_is_at(&own));
    CHECK(writes(s, "hello") && went_to(6000, 1, 53, 5) && hears(s, "hello", "10.0.0.1:53"));
    /* Its port is taken for another client, which learns it from its stream, and for a server. */
    CHECK(UPDATE(OBJECT("b"), TEXT("b/to", "one:53"), TEXT("b/from", "0.0.0.0:6000")) == OK);
    Stream *second = open_now(ALL "/b/data");
    CHECK(stream_read(second, &byte, 1, NULL, SOON_MS) == ERROR_NETWORK_PORT_IN_USE);
    UDP_SETTING("b", "state", "failed");
    CHECK(UPDATE(OBJECT("c"), INT("c/port", 6000)) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(stream_close(second) == OK && stream_close(s) == OK);

    CHECK(UPDATE(OBJECT("a"), TEXT("a/from", "127.0.0.1:5000")) == OK && last_is_at(&local));
    UDP_SETTING("a", "from", "127.0.0.1:5000");
    UDP_SETTING("a", "port", "5000");
    CHECK(UPDATE(OBJECT("b"), TEXT("b/from", "10.0.0.7:5000")) == ERROR_NETWORK_PORT_IN_USE);
    Stream *answer = open_now(SERVER "/10.0.0.4:9"); /* its path has only the port */
    CHECK(writes(answer, "hi") && went_to(5000, 4, 9, 2) && stream_close(answer) == OK);
    CHECK(UPDATE(OBJECT("b"), TEXT("b/from", "192.0.2.1:5001")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(REMOVE("a")) == OK);
    check_nothing_left();
}

static void test_full(void)
{
    Stream *server = open_now(SERVER);
    Stream *a = open_now(SERVER "/10.0.0.4:1"), *b = open_now(SERVER "/10.0.0.4:2"), *client = open_now(FOUR);
    Call one = { .kind = DO_WRITE, .stream = a }, two = { .kind = DO_WRITE, .stream = b };

    set_udp_full(true);
    CHECK(is_ready(a, WAIT_WRITE, 0)); /* not known yet */
    start_waiting(&one);
    start_waiting(&two);
    CHECK(stream_write(client, "x", 1, NULL, 0) == ERROR_TIME_LIMIT);
    CHECK(!is_ready(a, WAIT_WRITE, 0) && !is_ready(client, WAIT_WRITE, 0));
    set_udp_full(false);
    CHECK(finish(&one) == OK && finish(&two) == OK);
    CHECK(is_ready(a, WAIT_WRITE, 0) && is_ready(client, WAIT_WRITE, 0));

    /* The server closes while one waits to answer. */
    set_udp_full(true);
    start_waiting(&one);
    CHECK(stream_close(server) == OK);
    CHECK(finish(&one) == ERROR_GONE);
    set_udp_full(false);
    CHECK(stream_close(a) == OK && stream_close(b) == OK && stream_close(client) == OK);
    check_nothing_left();
}

/* TCP and UDP together. */
static void test_most(void)
{
    Stream *streams[MOST];

    for (int i = 0; i < MOST; i++)
        streams[i] = open_now(i % 2 ? ONE : "/net/tcp/10.0.0.1:80");
    CHECK(open_fails(ONE, 0) == ERROR_NO_MEMORY && open_fails(SERVER, 0) == ERROR_NO_MEMORY);
    CHECK(UPDATE(OBJECT("a"), INT("a/port", 1)) == ERROR_NO_MEMORY);
    for (int i = 0; i < MOST; i++)
        CHECK(stream_close(streams[i]) == OK);
    check_nothing_left();
}

static void test_restart(void)
{
    Stream *client = open_now(ONE), *server = open_now(SERVER), *answer = open_now(SERVER "/10.0.0.4:1");
    Call read = { .kind = DO_READ, .stream = client }, listen = { .kind = DO_READ, .stream = server };
    Call write = { .kind = DO_WRITE, .stream = answer };

    start_waiting(&read);
    start_waiting(&listen);
    set_udp_full(true);
    start_waiting(&write);
    CHECK(driver_restart(&fake_driver.common) == OK);
    CHECK(finish(&read) == ERROR_NETWORK_CONNECTION_LOST && finish(&listen) == ERROR_NETWORK_CONNECTION_LOST &&
          finish(&write) == ERROR_NETWORK_CONNECTION_LOST);
    set_udp_full(false);
    UDP_SETTING("1", "state", "failed");
    CHECK(strcmp(names_in("/net/udp/server"), "") == 0);
    CHECK(open_fails(SERVER "/10.0.0.4:1", 0) == ERROR_FILE_NOT_FOUND);
    Stream *again = open_now(SERVER);
    CHECK(stream_close(client) == OK && stream_close(server) == OK && stream_close(answer) == OK);
    arrive_udp(5000, 5, 100, "a", 1);
    CHECK(hears(again, "a", "10.0.0.5:100") && stream_close(again) == OK);
    check_nothing_left();
}

/* ---- Threads ---- */

static atomic_int busy;

/* Answers through the server, which closes now and then, and has clients of its own. */
static void run_client(void *arg)
{
    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        Stream *answer, *client = open_now(ONE);
        Error e = stream_open(SERVER "/10.0.0.4:1", OPEN_WRITE, &answer, 0);

        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND);
        CHECK(writes(client, "hello") && hears(client, "hello", "10.0.0.1:53"));
        if (e == OK) {
            e = stream_write(answer, "x", 1, NULL, SOON_MS);
            CHECK(e == OK || e == ERROR_GONE);
            CHECK(stream_close(answer) == OK);
        }
        CHECK(stream_close(client) == OK);
    }
    atomic_fetch_sub(&busy, 1);
}

static void test_threads(void)
{
    atomic_store(&busy, THREADS);
    for (int i = 0; i < THREADS; i++)
        CHECK(thread_create("client", run_client, NULL, STACK, PRIORITY_NORMAL));
    uint64_t end = time_now_us() + SOON_US;
    while (atomic_load(&busy) > 0 && time_now_us() < end) {
        Stream *server = open_now(SERVER);

        arrive_udp(5000, 5, 100, "a", 1);
        CHECK(hears(server, "a", "10.0.0.5:100"));
        CHECK(stream_close(server) == OK);
    }
    CHECK(atomic_load(&busy) == 0);
    check_nothing_left();
}

static void test_all(void)
{
    test_client();
    test_client_errors();
    test_everybody();
    test_sizes();
    test_created();
    test_server();
    test_from();
    test_full();
    test_most();
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    resolver_init();
    modules_init();
    net_set_time(give_time);
    waits_set_stopped(count_sleep);
    big = mem_alloc(LARGEST + 1);
    back = mem_alloc(LARGEST + 1);
    CHECK(big && back);
    for (size_t i = 0; i <= LARGEST; i++)
        big[i] = (char)(i * 7 + i / 256);
    CHECK(open_fails(SERVER, 0) == ERROR_NETWORK_NONE && open_fails(ONE, 0) == ERROR_NETWORK_NONE);
    drivers_start(fake_drivers);
    test_all();
    test_restart();
    set_events_first(true);
    size_t before = settled_memory();
    test_all();
    test_threads();
    CHECK(settled_memory() == before);
    test_end();
}

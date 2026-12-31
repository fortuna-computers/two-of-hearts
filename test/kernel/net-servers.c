/* /net/tcp/connections and /net/tcp/server: connections that programs create, their settings, and servers, with a
 * network of the test's own. */
#include "net-tests.h"

#include "module.h"
#include "net/internal.h"

#define ALL "/net/tcp/connections"
#define PAGE ALL "/page1"
#define SERVER "/net/tcp/server/80"
#define MOST 32
#define WAITING 8 /* visitors that a server keeps */
#define CLIENTS 3
#define VISITORS 1000 /* of all of them */

/* ---- Short forms ---- */

#define OBJECT(name) { .action = DB_SET, .key = name, .value.type = DB_OBJECT }
#define TEXT(name, to) { .action = DB_SET, .key = name, .value = { .type = DB_TEXT, .text = to } }
#define INT(name, number) { .action = DB_SET, .key = name, .value = { .type = DB_INT, .integer = number } }
#define BOOL(name, is) { .action = DB_SET, .key = name, .value = { .type = DB_BOOL, .boolean = is } }
#define REMOVE(name) { .action = DB_REMOVE, .key = name }
#define UPDATE(path, ...) update(path, (DbChange[]){ __VA_ARGS__, { 0 } })
#define CREATE_TO(name, to) UPDATE(ALL, OBJECT(name), TEXT(name "/to", to))
#define CREATE_PORT(name, port) UPDATE(ALL, OBJECT(name), INT(name "/port", port))
#define CREATE_FROM(name, from) UPDATE(ALL, OBJECT(name), TEXT(name "/from", from))
#define NAMES(expected) CHECK(strcmp(names_in(ALL), expected) == 0)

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

#define WAIT_NAMES(expected)                     \
    WAIT_SOON(strcmp(names_in(ALL), expected) == 0); \
    NAMES(expected)

static bool state_is(const char *path, const char *expected)
{
    return strcmp(setting(path, "state"), expected) == 0;
}

#define WAIT_STATE(name, expected)                         \
    WAIT_SOON(state_is(ALL "/" name "/settings", expected)); \
    CHECK(state_is(ALL "/" name "/settings", expected))

/* Reads one message of a server; path gets that of the visitor's folder. */
static Error read_visitor(Stream *server, char path[64], uint32_t limit_ms)
{
    char message[100], sender[SENDER_SIZE];
    size_t got;

    Error e = stream_read_from(server, message, sizeof message - 1, &got, sender, sizeof sender, limit_ms);
    if (e != OK)
        return e;
    message[got] = '\0';
    char *space = strchr(message, ' ');
    CHECK(space && strncmp(sender, "10.0.0.5:", 9) == 0);
    if (!space)
        test_end();
    *space = '\0';
    CHECK(strcmp(message, sender) == 0);
    snprintf(path, 64, "%s", space + 1);
    return OK;
}

static Stream *open_inside(const char *folder, const char *name)
{
    char path[80];

    snprintf(path, sizeof path, "%s/%s", folder, name);
    return open_now(path);
}

static bool echoes(Stream *s)
{
    return stream_write(s, "hello", 5, NULL, SOON_MS) == OK && reads(s, "hello");
}

/* ---- Creating ---- */

static void test_refused(void)
{
    static char long_name[258];

    CHECK(CREATE_PORT("there", 81) == OK);
    CHECK(UPDATE(ALL, OBJECT("a")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 1), TEXT("a/to", "10.0.0.1:80")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), TEXT("a/type", "folder")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 1), INT("a/other", 1)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), TEXT("a/to/b", "10.0.0.1:80")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/to", 1)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), TEXT("a/port", "80")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, TEXT("a", "10.0.0.1:80")) == ERROR_BAD_REQUEST);
    CHECK(CREATE_TO("a", "10.0.0.1") == ERROR_BAD_REQUEST);
    CHECK(CREATE_TO("a", "") == ERROR_BAD_REQUEST);
    CHECK(CREATE_PORT("a", 65536) == ERROR_BAD_REQUEST);
    CHECK(CREATE_PORT("a", -1) == ERROR_BAD_REQUEST);
    CHECK(CREATE_PORT("there", 82) == ERROR_FILE_EXISTS);
    CHECK(CREATE_PORT("12", 82) == ERROR_FILE_BAD_NAME);
    CHECK(CREATE_PORT("a:1", 82) == ERROR_FILE_BAD_NAME);
    CHECK(CREATE_PORT("..", 82) == ERROR_FILE_BAD_NAME);
    CHECK(CREATE_PORT("a~1b", 82) == ERROR_FILE_BAD_NAME);
    memset(long_name, 'a', 256);
    CHECK(UPDATE(ALL, OBJECT(long_name)) == ERROR_FILE_BAD_NAME);
    CHECK(UPDATE(ALL, INT("there/port", 83)) == ERROR_NOT_SUPPORTED);
    CHECK(UPDATE(ALL, REMOVE("there/port")) == ERROR_NOT_SUPPORTED);
    CHECK(UPDATE(ALL, { .action = DB_MOVE, .key = "there", .new_key = "b" }) == ERROR_NOT_SUPPORTED);
    CHECK(UPDATE(ALL, REMOVE("a")) == ERROR_FILE_NOT_FOUND);
    CHECK(CREATE_PORT("a", 81) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(CREATE_PORT("a", 99) == ERROR_NETWORK_PORT_IN_USE);
    NAMES("there ");
    CHECK(atomic_load(&fakes_open) == 1);
    CHECK(UPDATE(ALL, REMOVE("there")) == OK);
    check_nothing_left();
}

static void test_several(void)
{
    /* All or none: found before, or only when the port is taken. */
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 81), OBJECT("b"), INT("b/port", -1)) == ERROR_BAD_REQUEST);
    check_nothing_left();
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 81), OBJECT("c"), TEXT("c/to", "10.0.0.4:80"), OBJECT("b"),
                 INT("b/port", 81)) == ERROR_NETWORK_PORT_IN_USE);
    check_nothing_left();
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 81), OBJECT("a"), INT("a/port", 82)) == ERROR_FILE_EXISTS);
    check_nothing_left();

    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 81), OBJECT("b~0"), TEXT("b~0/to", "one:80")) == OK);
    NAMES("a b~ ");
    /* The same name and port again, after what had them. */
    CHECK(UPDATE(ALL, REMOVE("a"), OBJECT("a"), INT("a/port", 81), REMOVE("b~0")) == OK);
    NAMES("a ");
    CHECK(UPDATE(ALL, REMOVE("a"), REMOVE("a")) == ERROR_FILE_NOT_FOUND);
    CHECK(UPDATE(ALL, REMOVE("a")) == OK);
    check_nothing_left();
}

/* With the calls that programs have. */
static void test_calls(void)
{
    Database *db = open_db(ALL, OPEN_WRITE);
    Stream *changed;

    CHECK(db_subscribe(db, "", &changed) == OK);
    CHECK(db_set_empty(db, "page1", DB_OBJECT) == OK && db_set_text(db, "page1/to", "10.0.0.5:80") == OK);
    CHECK(db_flush(db) == OK);
    CHECK(stream_read(changed, NULL, 0, NULL, SOON_MS) == OK);
    CHECK(open_error(ALL "/page1/data/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(strcmp(names_in(PAGE), "data settings ") == 0);
    CHECK(db_set_empty(db, "page1", DB_OBJECT) == OK && db_set_int(db, "page1/port", 0) == OK);
    CHECK(db_flush(db) == ERROR_FILE_EXISTS);
    db_undo(db);
    CHECK(db_remove(db, "page1") == OK && db_flush(db) == OK);
    CHECK(stream_close(changed) == OK && db_close(db) == OK);
    check_nothing_left();
}

static void test_created(void)
{
    char byte;

    CHECK(CREATE_TO("page1", "10.0.0.5:80") == OK); /* it opens only when told */
    WAIT_SOON(atomic_load(&fakes_open) == 1);
    SETTING_OF("page1", "state", "connecting");
    SETTING_OF("page1", "to", "10.0.0.5:80");
    SETTING_OF("page1", "port", "none");
    Stream *s = open_now(PAGE "/data");
    CHECK(open_error(PAGE "/data", OPEN_READ) == ERROR_IN_USE);
    CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT);
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_TIME_LIMIT);
    CHECK(!is_ready(s, WAIT_READ, 0) && !is_ready(s, WAIT_WRITE, 0));
    let_open();
    CHECK(is_ready(s, WAIT_WRITE, SOON_MS) && echoes(s));
    SETTING_OF("page1", "state", "open");
    pass_seconds(31); /* it matters no more */
    thread_sleep(20);
    CHECK(echoes(s));
    CHECK(stream_close(s) == OK);
    check_nothing_left();

    /* The reason why it failed is told when it is used. */
    CHECK(UPDATE(ALL, OBJECT("bad"), TEXT("bad/to", "bad:80"), OBJECT("missing"),
                 TEXT("missing/to", "missing:80")) == OK);
    WAIT_STATE("bad", "failed");
    SETTING_OF("bad", "error", "connection refused");
    s = open_now(ALL "/bad/data");
    CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_NETWORK_REFUSED);
    CHECK(is_ready(s, WAIT_WRITE, 0) && stream_write(s, "x", 1, NULL, 0) == ERROR_NETWORK_REFUSED);
    CHECK(stream_close(s) == OK);
    s = open_now(ALL "/missing/data");
    CHECK(stream_read(s, &byte, 1, NULL, SOON_MS) == ERROR_NETWORK_NOT_FOUND);
    CHECK(stream_close(s) == OK);

    set_online(false);
    CHECK(CREATE_TO("page1", "one:80") == OK);
    SETTING_OF("page1", "state", "failed");
    s = open_now(PAGE "/data");
    CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_NETWORK_NONE);
    CHECK(stream_close(s) == OK);
    set_online(true);
    check_nothing_left();
}

/* ---- Settings ---- */

#define CHANGE(...) UPDATE(PAGE "/settings", __VA_ARGS__)

static void check_driver(bool keepalive, bool no_delay, bool ended)
{
    lock(&fake_lock);
    CHECK(last_fake->keepalive == keepalive && last_fake->no_delay == no_delay &&
          last_fake->ended_sending == ended);
    unlock(&fake_lock);
}

static void test_settings(void)
{
    char byte;

    CHECK(CREATE_TO("page1", "10.0.0.5:80") == OK);
    WAIT_SOON(atomic_load(&fakes_open) == 1);
    Stream *s = open_now(PAGE "/data");
    CHECK(CHANGE(BOOL("keepalive", true), BOOL("other", true)) == ERROR_NOT_SUPPORTED);
    CHECK(CHANGE(BOOL("keepalive", true), INT("no_delay", 1)) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(BOOL("keepalive", true), TEXT("state", "open")) == ERROR_NOT_SUPPORTED);
    CHECK(CHANGE(REMOVE("keepalive")) == ERROR_NOT_SUPPORTED);
    CHECK(CHANGE(BOOL("sending", false), BOOL("sending", true)) == ERROR_BAD_REQUEST);
    SETTING_OF("page1", "keepalive", "false");
    SETTING_OF("page1", "sending", "true");
    CHECK(CHANGE(BOOL("keepalive", true), BOOL("sending", true)) == OK);
    SETTING_OF("page1", "keepalive", "true");
    let_open();
    CHECK(is_ready(s, WAIT_WRITE, SOON_MS));
    check_driver(true, false, false);
    CHECK(CHANGE(BOOL("keepalive", false), BOOL("no_delay", true)) == OK);
    check_driver(false, true, false);

    /* Only the sending ends: who reads goes on, and who waits to write gives up. */
    Call read = { .kind = DO_READ, .stream = s }, write = { .kind = DO_WRITE };
    start_waiting(&read);
    CHECK(CHANGE(BOOL("sending", false)) == OK);
    CHECK(finish(&read) == ERROR_STREAM_END); /* the other side ended too */
    CHECK(is_ready(s, WAIT_WRITE, 0) && stream_write(s, "x", 1, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(BOOL("sending", true)) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(BOOL("sending", false)) == OK);
    SETTING_OF("page1", "sending", "false");
    SETTING_OF("page1", "state", "open");
    CHECK(stream_close(s) == OK);

    CHECK(CREATE_TO("page1", "10.0.0.1:80") == OK);
    s = open_now(PAGE "/data");
    CHECK(is_ready(s, WAIT_WRITE, SOON_MS));
    write.stream = s;
    start_waiting(&write); /* full */
    CHECK(CHANGE(BOOL("sending", false)) == OK);
    CHECK(finish(&write) == ERROR_BAD_REQUEST);
    CHECK(stream_read(s, &byte, 1, NULL, 0) == OK);
    CHECK(stream_close(s) == OK);

    /* All before it opens. */
    CHECK(CREATE_TO("page1", "10.0.0.5:80") == OK);
    WAIT_SOON(atomic_load(&fakes_open) == 1);
    CHECK(CHANGE(BOOL("no_delay", true), BOOL("keepalive", true), BOOL("sending", false)) == OK);
    s = open_now(PAGE "/data");
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_BAD_REQUEST);
    let_open();
    CHECK(stream_read(s, &byte, 1, NULL, SOON_MS) == ERROR_STREAM_END);
    check_driver(true, true, true);
    Database *settings = open_db(PAGE "/settings", OPEN_WRITE);
    CHECK(stream_close(s) == OK);
    CHECK(db_set_bool(settings, "keepalive", false) == OK && db_flush(settings) == ERROR_GONE);
    db_abandon(settings);
    check_nothing_left();
}

/* ---- Removing, and time ---- */

static void test_removed(void)
{
    char byte;
    Stream *s = open_now("/net/tcp/10.0.0.1:80"), *server = open_now(SERVER);
    Call read = { .kind = DO_READ, .stream = s }, accept = { .kind = DO_READ, .stream = server };
    Call open = { .kind = DO_OPEN, .path = "/net/tcp/10.0.0.4:80" };

    start_waiting(&read);
    start_waiting(&accept);
    start_waiting(&open);
    NAMES("1 2 3 ");
    CHECK(UPDATE(ALL, REMOVE("1"), REMOVE("2"), REMOVE("3")) == OK);
    CHECK(finish(&read) == ERROR_GONE && finish(&accept) == ERROR_GONE && finish(&open) == ERROR_GONE);
    check_nothing_left();
    CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_GONE);
    CHECK(stream_write(s, "x", 1, NULL, 0) == ERROR_GONE);
    CHECK(stream_read(server, &byte, 1, NULL, 0) == ERROR_GONE);
    Stream *again = open_now(SERVER); /* its port is free */
    CHECK(stream_close(s) == OK && stream_close(server) == OK && stream_close(again) == OK);
    CHECK(CREATE_TO("page1", "silent:80") == OK && UPDATE(ALL, REMOVE("page1")) == OK);
    check_nothing_left();
}

static void test_time(void)
{
    char byte;

    CHECK(UPDATE(ALL, OBJECT("page1"), TEXT("page1/to", "10.0.0.4:80"), OBJECT("page2"),
                 TEXT("page2/to", "silent:80"), OBJECT("free"), INT("free/port", 0), OBJECT("page3"),
                 TEXT("page3/to", "10.0.0.1:80")) == OK);
    Stream *one = open_now(PAGE "/data"), *two = open_now(ALL "/page2/data");
    Call open = { .kind = DO_OPEN, .path = "/net/tcp/10.0.0.4:80" };
    start_waiting(&open); /* the short way has only the limit of its open */
    pass_seconds(29);
    thread_sleep(20);
    NAMES("page1 page2 free page3 1 ");
    pass_seconds(2);
    WAIT_NAMES("page1 page2 1 ");
    WAIT_STATE("page1", "failed");
    WAIT_STATE("page2", "failed");
    CHECK(stream_read(one, &byte, 1, NULL, 0) == ERROR_TIME_LIMIT);
    SETTING_OF("page1", "error", "took too long");
    SETTING_OF("page2", "error", "took too long");
    SETTING("state", "connecting");
    WAIT_SOON(atomic_load(&fakes_open) == 1 && part_value("searches") == 0);
    CHECK(atomic_load(&fakes_open) == 1 && part_value("searches") == 0);
    CHECK(UPDATE(ALL, REMOVE("1")) == OK && finish(&open) == ERROR_GONE);
    CHECK(stream_close(one) == OK && stream_close(two) == OK);
    check_nothing_left();
}

/* ---- Servers ---- */

static void test_server(void)
{
    char path[64], path2[64], small[10];
    size_t got;
    Stream *server = open_now(SERVER);

    CHECK(open_fails(SERVER, 0) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(open_fails("/net/tcp/server/99", 0) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(open_fails("/net/tcp/server/0", 0) == ERROR_FILE_BAD_NAME);
    CHECK(open_fails("/net/tcp/server/080", 0) == ERROR_FILE_BAD_NAME);
    CHECK(open_fails("/net/tcp/server/65536", 0) == ERROR_FILE_BAD_NAME);
    CHECK(open_fails("/net/tcp/server/80/x", 0) == ERROR_FILE_NOT_FOUND);
    CHECK(strcmp(names_in("/net/tcp/server"), "80 ") == 0);
    Database *ports = open_db("/net/tcp/server", OPEN_READ);
    CHECK(text_is(ports, "80/type", "stream"));
    CHECK(db_close(ports) == OK);
    CHECK(strcmp(names_in(FIRST "/settings"), "state from port program ") == 0);
    SETTING("state", "serving");
    SETTING("from", "0.0.0.0:80");
    SETTING("port", "80");
    CHECK(open_error(FIRST "/data", OPEN_READ) == ERROR_IN_USE);
    CHECK(stream_write(server, "x", 1, NULL, 0) == ERROR_NOT_SUPPORTED);
    CHECK(!is_ready(server, WAIT_READ, 0));
    CHECK(read_visitor(server, path, 0) == ERROR_TIME_LIMIT);

    visit(80, 2);
    CHECK(is_ready(server, WAIT_READ, SOON_MS));
    CHECK(stream_read(server, small, sizeof small, &got, 0) == ERROR_STREAM_MESSAGE_TOO_LONG && got > 30);
    CHECK(read_visitor(server, path, 0) == OK && strcmp(path, ALL "/2") == 0);
    CHECK(read_visitor(server, path2, SOON_MS) == OK && strcmp(path2, ALL "/3") == 0);
    SETTING_OF("2", "state", "open");
    SETTING_OF("2", "from", "10.0.0.100:80");
    CHECK(strncmp(setting(ALL "/2/settings", "to"), "10.0.0.5:", 9) == 0);
    Stream *one = open_inside(path, "data"), *two = open_inside(path2, "data");
    CHECK(open_error(ALL "/2/data", OPEN_READ) == ERROR_IN_USE);
    CHECK(echoes(two) && echoes(one));
    CHECK(UPDATE(ALL "/2/settings", BOOL("no_delay", true)) == OK);
    CHECK(stream_close(two) == OK);

    /* Those that somebody has opened stay, and the others go: read or not. */
    visit(80, 2);
    CHECK(read_visitor(server, path2, SOON_MS) == OK);
    WAIT_NAMES("1 2 3 4 ");
    CHECK(stream_close(server) == OK);
    NAMES("2 ");
    CHECK(strcmp(names_in("/net/tcp/server"), "") == 0);
    CHECK(echoes(one) && stream_close(one) == OK);
    check_nothing_left();
}

static void test_visitors_leave(void)
{
    char path[64], byte;
    Stream *server = open_now(SERVER);

    visit(80, 1);
    WAIT_NAMES("1 2 ");
    arrive("bye", true); /* it leaves before anybody has read of it */
    CHECK(read_visitor(server, path, 0) == OK);
    Stream *s = open_inside(path, "data");
    CHECK(reads(s, "bye") && stream_read(s, &byte, 1, NULL, 0) == ERROR_STREAM_END);
    CHECK(stream_close(s) == OK);

    visit(80, 1);
    WAIT_NAMES("1 2 ");
    break_last();
    CHECK(read_visitor(server, path, 0) == OK);
    s = open_inside(path, "data");
    CHECK(stream_read(s, &byte, 1, NULL, 0) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(stream_close(s) == OK);

    /* 30 s for each to be opened, whether it was read or not. The server has no limit. */
    visit(80, 3);
    WAIT_NAMES("1 2 3 4 ");
    CHECK(read_visitor(server, path, 0) == OK && read_visitor(server, path, 0) == OK);
    s = open_inside(path, "data");
    pass_seconds(31);
    WAIT_NAMES("1 3 ");
    CHECK(read_visitor(server, path, 0) == ERROR_TIME_LIMIT);
    CHECK(echoes(s) && stream_close(s) == OK && stream_close(server) == OK);
    check_nothing_left();
}

static void test_many_visitors(void)
{
    char path[64];
    Stream *server = open_now(SERVER);

    visit(80, 20);
    WAIT_SOON(visitors_waiting(80) == 20 - WAITING);
    thread_sleep(20);
    CHECK(visitors_waiting(80) == 20 - WAITING && part_value("connections_open") == 1 + WAITING);
    for (unsigned i = 0; i < 20; i++) {
        CHECK(read_visitor(server, path, SOON_MS) == OK);
        unsigned left = i + 1 + WAITING < 20 ? 20 - WAITING - i - 1 : 0;
        WAIT_SOON(visitors_waiting(80) == left);
        CHECK(visitors_waiting(80) == left);
        if (i % 2) {
            Stream *s = open_inside(path, "data");
            CHECK(echoes(s) && stream_close(s) == OK);
        }
    }
    CHECK(part_value("connections_open") == 11);
    CHECK(stream_close(server) == OK);
    check_nothing_left();
}

static void test_most(void)
{
    Stream *streams[MOST], *server = open_now(SERVER);
    char path[64];

    for (int i = 1; i < MOST; i++)
        streams[i] = open_now("/net/tcp/10.0.0.1:80");
    CHECK(CREATE_TO("page1", "10.0.0.1:80") == ERROR_NO_MEMORY);
    CHECK(open_fails("/net/tcp/server/81", 0) == ERROR_NO_MEMORY);
    CHECK(UPDATE(ALL, REMOVE("5"), OBJECT("a"), INT("a/port", 1), OBJECT("b"), INT("b/port", 2)) ==
          ERROR_NO_MEMORY);
    visit(80, 1);
    thread_sleep(20);
    CHECK(visitors_waiting(80) == 1 && part_value("connections_open") == MOST);
    CHECK(stream_close(streams[1]) == OK);
    CHECK(read_visitor(server, path, SOON_MS) == OK);
    streams[1] = open_inside(path, "data");
    CHECK(echoes(streams[1]));
    for (int i = 1; i < MOST; i++)
        CHECK(stream_close(streams[i]) == OK);
    CHECK(stream_close(server) == OK);
    check_nothing_left();
}

static void test_created_server(void)
{
    char path[64];

    CHECK(CREATE_PORT("page1", 0) == OK);
    const char *port = setting(PAGE "/settings", "port");
    CHECK(strlen(port) == 5 && port[0] == '4');
    unsigned number = 0;
    CHECK(sscanf(port, "%u", &number) == 1);
    visit((uint16_t)number, 1);
    Stream *server = open_now(PAGE "/data");
    CHECK(open_error(PAGE "/data", OPEN_READ) == ERROR_IN_USE);
    CHECK(read_visitor(server, path, SOON_MS) == OK && strcmp(path, FIRST) == 0);
    pass_seconds(31); /* only the visitor had a limit left */
    WAIT_NAMES("page1 ");
    Database *settings = open_db(PAGE "/settings", OPEN_WRITE);
    CHECK(db_set_bool(settings, "keepalive", true) == ERROR_FILE_READ_ONLY && db_close(settings) == OK);
    CHECK(stream_close(server) == OK);
    check_nothing_left();

    set_online(false); /* serving needs no network */
    server = open_now(SERVER);
    CHECK(stream_close(server) == OK);
    set_online(true);
}

/* This side's address: of a server, and of a connection. */
static void test_from(void)
{
    static const NetworkAddress local = { .bytes = { 127, 0, 0, 1 }, .port = 81 };
    static const NetworkAddress chosen = { .bytes = { 10, 0, 0, 7 }, .port = 6000 };
    const char *from;

    CHECK(CREATE_FROM("a", "localhost:81") == OK && last_is_at(&local));
    SETTING_OF("a", "from", "127.0.0.1:81");
    SETTING_OF("a", "port", "81");
    CHECK(strcmp(names_in("/net/tcp/server"), "81 ") == 0);
    /* One server for each port. The driver would allow the first two. */
    CHECK(CREATE_FROM("b", "10.0.0.7:81") == ERROR_NETWORK_PORT_IN_USE);
    CHECK(CREATE_FROM("b", "127.0.0.2:81") == ERROR_NETWORK_PORT_IN_USE);
    CHECK(CREATE_FROM("b", "127.0.0.1:81") == ERROR_NETWORK_PORT_IN_USE);
    CHECK(CREATE_PORT("b", 81) == ERROR_NETWORK_PORT_IN_USE);
    CHECK(open_fails("/net/tcp/server/81", 0) == ERROR_NETWORK_PORT_IN_USE);
    NAMES("a ");
    CHECK(atomic_load(&fakes_open) == 1);
    visit(81, 1); /* the first one is still whole */
    WAIT_NAMES("a 1 ");
    CHECK(UPDATE(ALL, REMOVE("a"), OBJECT("b"), TEXT("b/from", "10.0.0.7:81")) == OK);
    CHECK(UPDATE(ALL, REMOVE("b")) == OK);
    check_nothing_left();

    CHECK(CREATE_FROM("a", "10.0.0.7:0") == OK);
    from = setting(ALL "/a/settings", "from");
    CHECK(strncmp(from, "10.0.0.7:4", 10) == 0 && strlen(from) == 14);
    CHECK(CREATE_FROM("b", "0.0.0.0:82") == OK && last_is_at(&(NetworkAddress){ .port = 82 }));
    SETTING_OF("b", "from", "0.0.0.0:82");
    CHECK(UPDATE(ALL, REMOVE("a"), REMOVE("b")) == OK);

    CHECK(CREATE_FROM("a", "192.0.2.1:81") == ERROR_BAD_REQUEST); /* not ours */
    CHECK(CREATE_FROM("a", "10.0.0.7") == ERROR_BAD_REQUEST);
    CHECK(CREATE_FROM("a", "one:81") == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/from", 81)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), INT("a/port", 81), TEXT("a/from", "127.0.0.1:81")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), TEXT("a/from", "127.0.0.1:81"), INT("a/port", 81)) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(ALL, OBJECT("a"), TEXT("a/to", "10.0.0.1:80"), TEXT("a/from", "127.0.0.1:81"),
                 INT("a/port", 81)) == ERROR_BAD_REQUEST);
    check_nothing_left();
    CHECK(UPDATE(ALL, OBJECT("a"), TEXT("a/from", "127.0.0.1:81"), OBJECT("b"), TEXT("b/to", "10.0.0.4:80"),
                 TEXT("b/from", "127.0.0.1:0"), OBJECT("c"), TEXT("c/from", "10.0.0.7:81")) ==
          ERROR_NETWORK_PORT_IN_USE);
    check_nothing_left();

    /* A connection; and the next one of the same flush has none of its own. */
    CHECK(UPDATE(ALL, OBJECT("page1"), TEXT("page1/from", "10.0.0.7:6000"), TEXT("page1/to", "10.0.0.1:80")) == OK);
    WAIT_STATE("page1", "open");
    CHECK(last_is_at(&chosen));
    CHECK(UPDATE(ALL, REMOVE("page1"), OBJECT("a"), TEXT("a/from", "10.0.0.7:81"), OBJECT("page1"),
                 TEXT("page1/to", "10.0.0.1:80")) == OK);
    WAIT_STATE("page1", "open");
    CHECK(last_is_at(&(NetworkAddress){ 0 }));
    CHECK(UPDATE(ALL, REMOVE("page1"), REMOVE("a")) == OK);
    check_nothing_left();
}

static void test_restart(void)
{
    char path[64];
    Stream *server = open_now(SERVER), *visitor;
    Call read = { .kind = DO_READ, .stream = server };

    CHECK(CREATE_TO("page1", "10.0.0.4:80") == OK);
    visit(80, 2);
    CHECK(read_visitor(server, path, SOON_MS) == OK);
    visitor = open_inside(path, "data");
    CHECK(read_visitor(server, path, SOON_MS) == OK);
    start_waiting(&read);
    CHECK(driver_restart(&fake_driver.common) == OK);
    CHECK(finish(&read) == ERROR_NETWORK_CONNECTION_LOST);
    SETTING("state", "failed");
    SETTING_OF("page1", "state", "failed");
    CHECK(strcmp(names_in("/net/tcp/server"), "") == 0);
    Stream *again = open_now(SERVER);
    CHECK(stream_close(server) == OK);
    CHECK(stream_write(visitor, "x", 1, NULL, 0) == ERROR_NETWORK_CONNECTION_LOST);
    CHECK(stream_close(visitor) == OK && UPDATE(ALL, REMOVE("page1")) == OK);
    CHECK(atomic_load(&fakes_open) == 1 && stream_close(again) == OK);
    check_nothing_left();
}

/* ---- Threads ---- */

static atomic_int busy, visits_left;

/* Brings visitors, and creates and removes connections meanwhile. */
static void run_client(void *arg)
{
    const char *const names[] = { "a", "b", "c" };
    const char *name = names[(intptr_t)arg];
    char to_key[8];

    snprintf(to_key, sizeof to_key, "%s/to", name);
    while (atomic_fetch_sub(&visits_left, 1) > 0) {
        Error e = UPDATE(ALL, OBJECT(name), TEXT(to_key, "two:80"));

        CHECK(e == OK || e == ERROR_NO_MEMORY);
        visit(80, 1);
        if (e == OK)
            CHECK(UPDATE(ALL, REMOVE(name)) == OK);
    }
    atomic_fetch_sub(&busy, 1);
}

static void test_threads(void)
{
    char path[64];
    Stream *server = open_now(SERVER);

    atomic_store(&busy, CLIENTS);
    atomic_store(&visits_left, VISITORS);
    for (int i = 0; i < CLIENTS; i++)
        CHECK(thread_create("client", run_client, (void *)(intptr_t)i, STACK, PRIORITY_NORMAL));
    for (int i = 0; i < VISITORS; i++) {
        CHECK(read_visitor(server, path, SOON_MS) == OK);
        Stream *s = open_inside(path, "data");
        CHECK(echoes(s) && stream_close(s) == OK);
    }
    WAIT_SOON(atomic_load(&busy) == 0);
    CHECK(atomic_load(&busy) == 0 && read_visitor(server, path, 0) == ERROR_TIME_LIMIT);
    CHECK(stream_close(server) == OK);
    check_nothing_left();
}

static void test_all(void)
{
    test_refused();
    test_several();
    test_calls();
    test_created();
    test_settings();
    test_removed();
    test_time();
    test_server();
    test_visitors_leave();
    test_many_visitors();
    test_most();
    test_created_server();
    test_from();
}

void kernel_main(void)
{
    lock_init(&fake_lock);
    resolver_init();
    modules_init();
    net_set_time(give_time);
    waits_set_stopped(count_sleep);
    CHECK(open_fails(SERVER, 0) == ERROR_NETWORK_NONE);
    CHECK(CREATE_PORT("page1", 80) == ERROR_NETWORK_NONE);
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

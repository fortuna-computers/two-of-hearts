/* /net from programs, over 127.0.0.1 and with the platform's own network: net-client.c and net-server.c of
 * test/programs/ talk to each other. */
#include "network-common.h"
#include "program-tests.h"

#include "build/tests.h"
#include "stream.h"

#define CONNECTIONS "/net/tcp/connections"
#define CRASH_OPENS 3
#define LIMIT_MS (SOON_US / 1000)

static int64_t number_in(const char *entry, const char *key)
{
    char path[80];
    int64_t number = -1;
    Database *db;

    snprintf(path, sizeof path, CONNECTIONS "/%s/settings", entry);
    if (db_open(path, OPEN_READ, &db, NULL, 0) != OK)
        return -1; /* it has just gone */
    CHECK(db_get_int(db, key, &number) == OK);
    db_abandon(db);
    return number;
}

/* How many connections this program has. */
static int connections_of(int program_number)
{
    char all[512];
    int count = 0;

    snprintf(all, sizeof all, "%s", names_in(CONNECTIONS));
    for (char *name = all, *end; (end = strchr(name, ' ')); name = end + 1) {
        *end = '\0';
        count += number_in(name, "program") == program_number;
    }
    return count;
}

static bool nothing_left(void)
{
    return strcmp(names_in(CONNECTIONS), "") == 0;
}

static void use(const char *name)
{
    mem_free(program);
    program_name = name;
    program = program_file(name, &program_size);
}

/* The server, in either way, with both clients at once. Returns its port. */
static int test_talk(const char *way, int port)
{
    Started server, simple, controlled;
    char path[40], address[40];

    snprintf(path, sizeof path, "/net/tcp/server/%d", port);
    use("net-server");
    start_waiting(&server, way, path, NULL);
    CHECK(connections_of(server.number) == 1);
    if (*way == 'c')
        port = (int)number_in("echo", "port");
    CHECK(port > 0);

    snprintf(address, sizeof address, "127.0.0.1:%d", port);
    use("net-client");
    start_program(&simple, "s", address, NULL);
    start_program(&controlled, "c", address, NULL);
    wait_end(&simple);
    wait_end(&controlled);
    wait_end(&server);
    check_worked("net-client s", &simple.end);
    check_worked("net-client c", &controlled.end);
    check_worked("net-server", &server.end);
    wait_programs(0);
    WAIT_SOON(nothing_left());
    CHECK(nothing_left());
    return port;
}

/* What a program that crashes had open is gone, and the other side is told. */
static void test_crash(int port)
{
    Stream *server, *visitors[CRASH_OPENS];
    Started client;
    char path[80], address[40], message[120];
    size_t got;

    snprintf(path, sizeof path, "/net/tcp/server/%d", port);
    snprintf(address, sizeof address, "127.0.0.1:%d", port);
    CHECK(stream_open(path, OPEN_READ, &server, 0) == OK);
    use("net-client");
    start_waiting(&client, "x", address, NULL);
    CHECK(connections_of(client.number) == CRASH_OPENS);
    for (int i = 0; i < CRASH_OPENS; i++) {
        CHECK(stream_read(server, message, sizeof message - 1, &got, LIMIT_MS) == OK);
        message[got] = '\0';
        snprintf(path, sizeof path, "%s/data", strchr(message, ' ') + 1);
        CHECK(stream_open(path, OPEN_WRITE, &visitors[i], 0) == OK);
    }
    for (int i = 0; i < CRASH_OPENS; i++)
        CHECK(stream_write(visitors[i], "!", 1, NULL, LIMIT_MS) == OK);
    wait_end(&client);
    check_crashed(&client.end, "write to 0x8");
    wait_programs(0);
    CHECK(connections_of(client.number) == 0);
    for (int i = 0; i < CRASH_OPENS; i++) {
        Error e = stream_read(visitors[i], message, 1, NULL, LIMIT_MS);
        CHECK(e == ERROR_STREAM_END || e == ERROR_NETWORK_CONNECTION_LOST);
        CHECK(stream_close(visitors[i]) == OK);
    }
    CHECK(stream_close(server) == OK);
    CHECK(nothing_left());
}

void kernel_main(void)
{
    program_tests_init("net-client");
    drivers_start(network_only());
    int port = test_talk("c", 0);
    test_talk("s", port);
    test_crash(port);
    drivers_stop();
    test_end();
}

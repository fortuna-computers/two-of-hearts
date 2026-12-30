/* /net/wifi with the emulator's networks: found, joined, refused, lost and joined again, and a connection to this
 * PC over Wi-Fi. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "database.h"
#include "driver.h"
#include "fs.h"
#include "log.h"
#include "module.h"
#include "pc.h"
#include "resolver.h"
#include "settings.h"
#include "stream.h"
#include "test.h"

#define SOON_MS (SOON_US / 1000)
#define PASSWORD "twoofhearts"

static Driver *const drivers[] = { &network_driver.common, &wifi_driver.common, NULL };
static Database *known;

static Database *open_db(const char *path, unsigned how)
{
    Database *db;

    CHECK(db_open(path, how, &db, NULL, 0) == OK);
    if (!db)
        test_end();
    return db;
}

static bool text_is(Database *db, const char *key, const char *expected)
{
    char text[64];

    return db_get_text(db, key, text, sizeof text, NULL) == OK && strcmp(text, expected) == 0;
}

static void add(const char *name, const char *password)
{
    char key[40];

    snprintf(key, sizeof key, "%s/password", name);
    CHECK(db_set_empty(known, name, DB_OBJECT) == OK);
    CHECK(!password || db_set_text(known, key, password) == OK);
    CHECK(db_flush(known) == OK);
}

static void wait_state(const char *name, const char *expected)
{
    char key[40];

    snprintf(key, sizeof key, "%s/state", name);
    WAIT_SOON(text_is(known, key, expected));
    CHECK(text_is(known, key, expected));
}

static void test_nearby(void)
{
    static const char *const names[] = { "Hearts", "Cafe", "Neighbor" };
    Database *nearby = open_db("/net/wifi/nearby", OPEN_READ);
    bool needs = false;
    DbType type;

    for (int i = 0; i < 3; i++) {
        WAIT_SOON(db_get_type(nearby, names[i], &type) == OK);
        CHECK(db_get_type(nearby, names[i], &type) == OK);
    }
    CHECK(db_get_bool(nearby, "Hearts/needs_password", &needs) == OK && needs);
    CHECK(db_get_bool(nearby, "Cafe/needs_password", &needs) == OK && !needs);
    CHECK(db_close(nearby) == OK);
}

/* The address of this PC on its network, or false: it has none. */
static bool own_address(struct in_addr *address)
{
    NetworkInterface list[2];
    unsigned count;

    CHECK(network_driver.interfaces(NULL, list, 2, &count) == OK);
    memcpy(address, list[NETWORK_WIFI].address.bytes, sizeof *address);
    return address->s_addr != 0 && (ntohl(address->s_addr) >> 24) != 127;
}

/* Only Wi-Fi leads there. */
static void test_connection(void)
{
    struct sockaddr_in address = { .sin_family = AF_INET };
    socklen_t size = sizeof address;
    char path[60], host[INET_ADDRSTRLEN], byte = 0;
    Stream *s;
    Database *wifi = open_db("/net/interfaces/wifi", OPEN_READ);
    bool connected = false;

    WAIT_SOON(db_get_bool(wifi, "connected", &connected) == OK && connected);
    CHECK(connected && db_close(wifi) == OK);
    if (!own_address(&address.sin_addr)) {
        test_print("this PC has no network: no connection over Wi-Fi\n");
        return;
    }
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    inet_ntop(AF_INET, &address.sin_addr, host, sizeof host);
    address.sin_addr.s_addr = 0;
    CHECK(bind(listener, (struct sockaddr *)&address, size) == 0 && listen(listener, 1) == 0);
    CHECK(getsockname(listener, (struct sockaddr *)&address, &size) == 0);
    snprintf(path, sizeof path, "/net/tcp/%s:%u", host, ntohs(address.sin_port));
    Error e = stream_open(path, OPEN_WRITE, &s, SOON_MS);
    CHECK(e == OK);
    if (e == OK) {
        int visitor = accept(listener, NULL, NULL);
        CHECK(send(visitor, "h", 1, MSG_NOSIGNAL) == 1);
        CHECK(stream_read(s, &byte, 1, NULL, SOON_MS) == OK && byte == 'h');
        CHECK(stream_close(s) == OK);
        close(visitor);
    }
    close(listener);
}

static bool password_in_log(void)
{
    static char log[64 * 1024 + 1];

    log[log_read(log, sizeof log - 1)] = '\0';
    return strstr(log, PASSWORD) != NULL;
}

void kernel_main(void)
{
    network_init(0);
    wifi_init();
    network_set_connected(NETWORK_ETHERNET, false);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    fs_start();
    settings_start();
    known = open_db("/net/wifi/known", OPEN_WRITE);

    test_nearby();
    add("Hearts", PASSWORD);
    wait_state("Hearts", "connected");
    test_connection();

    /* Refused, and back. */
    add("Neighbor", PASSWORD);
    wait_state("Neighbor", "failed");
    CHECK(text_is(known, "Neighbor/error", "wrong password"));
    wait_state("Hearts", "connected");

    wifi_drop();
    CHECK(!text_is(known, "Hearts/state", "failed"));
    wait_state("Hearts", "away");
    wait_state("Hearts", "connected");

    add("Cafe", NULL);
    wait_state("Cafe", "connected");
    CHECK(text_is(known, "Hearts/state", "away"));
    CHECK(driver_restart(&wifi_driver.common) == OK);
    wait_state("Hearts", "connected"); /* the strongest */
    CHECK(!password_in_log());
    CHECK(db_close(known) == OK);
    drivers_stop();
    test_end();
}

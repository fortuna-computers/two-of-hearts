/* /net/names and /net/ping with the emulator's network, on this PC alone. */
#include "database.h"
#include "driver.h"
#include "module.h"
#include "pc.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define SOON_MS (SOON_US / 1000)

static Driver *const drivers[] = { &network_driver.common, NULL };

static void check_text(const char *path, const char *key, const char *expected)
{
    char text[40];
    Database *db;
    Error e = db_open(path, OPEN_READ, &db, NULL, SOON_MS);

    CHECK(e == OK);
    if (e != OK)
        return;
    CHECK(db_get_text(db, key, text, sizeof text, NULL) == OK && strcmp(text, expected) == 0);
    CHECK(db_close(db) == OK);
}

static void test_ping(void)
{
    static const char data[56];
    char text[20];
    size_t got;
    Stream *s;

    CHECK(stream_open("/net/ping/127.0.0.1", OPEN_WRITE, &s, SOON_MS) == OK);
    Error e = stream_write(s, data, sizeof data, NULL, SOON_MS);
    if (e == ERROR_NOT_SUPPORTED) {
        test_print("Linux doesn't allow pings here: not tested\n");
    } else {
        CHECK(e == OK && stream_read(s, text, sizeof text, &got, SOON_MS) == OK);
        CHECK(got >= 3 && text[got - 2] == '.');
    }
    CHECK(stream_close(s) == OK);
}

void kernel_main(void)
{
    network_init(0);
    resolver_init();
    modules_init();
    drivers_start(drivers);
    check_text("/net/names/localhost", "addresses/0", "127.0.0.1");
    check_text("/net/names/127.0.0.1", "name", "localhost");
    test_ping();
    drivers_stop();
    test_end();
}

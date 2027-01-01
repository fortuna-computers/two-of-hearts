/* For the tests of /net over real Wi-Fi: joins the network of real-network.h as a program does, through
 * /net/wifi/known. There is no card and no NVRAM, so what the board has saved isn't touched. Never put the name or the
 * password in a message: the log is kept. */
#ifndef NET_JOIN_H
#define NET_JOIN_H

#include "../kernel/database-values.h"

#include "c6.h"
#include "log.h"
#include "module.h"
#include "nano.h"
#include "net/wifi.h"
#include "network.h"
#include "real-network.h"
#include "resolver.h"
#include "settings.h"
#include "stream.h"
#include "wifi.h"

static Driver *const net_drivers[] = { &network_driver.common, &c6_driver, &wifi_driver.common, NULL };

static Database *known;
static char network_key[WIFI_KEY_SIZE];
static char router[48]; /* its address */

static inline unsigned since_ms(uint64_t start_us)
{
    return (unsigned)((time_now_us() - start_us) / 1000);
}

/* Of a database at a path, or "" if it isn't there. */
static inline const char *text_at(const char *path, const char *key)
{
    static char text[80];
    Database *db;

    text[0] = '\0';
    if (db_open(path, OPEN_READ, &db, NULL, 0) != OK)
        return text;
    db_get_text(db, key, text, sizeof text, NULL);
    db_abandon(db);
    return text;
}

static inline const char *of_network(const char *key)
{
    static char text[40];
    char whole[WIFI_KEY_SIZE + 16];

    snprintf(whole, sizeof whole, "%s/%s", network_key, key);
    text[0] = '\0';
    db_get_text(known, whole, text, sizeof text, NULL);
    return text;
}

static inline bool is_state(const char *expected)
{
    return strcmp(of_network("state"), expected) == 0;
}

/* Adds the network, or gives it this password, and waits for the end as a program does, woken by each change. */
static inline void add_network(const char *with_password)
{
    char key[WIFI_KEY_SIZE + 16];
    Stream *changes;

    snprintf(key, sizeof key, "%s/password", network_key);
    CHECK(db_subscribe(known, network_key, &changes) == OK);
    if (!of_network("state")[0])
        CHECK(db_set_empty(known, network_key, DB_OBJECT) == OK);
    CHECK(db_set_text(known, key, with_password) == OK);
    uint64_t start_us = time_now_us();
    CHECK(db_flush(known) == OK);
    while (is_state("joining") && since_ms(start_us) < 60000)
        stream_read(changes, NULL, 0, NULL, 1000);
    log_info("test", "%s after %u ms", of_network("state"), since_ms(start_us));
    CHECK(stream_close(changes) == OK);
}

/* Once its device is there. */
static inline void open_known(void)
{
    WAIT_SOON(db_open("/net/wifi/known", OPEN_WRITE, &known, NULL, 0) == OK);
    CHECK(known);
    if (!known)
        test_end();
    wifi_key(name, network_key);
}

static inline bool has_address(void)
{
    return text_at("/net/interfaces/wifi", "address")[0] != '\0';
}

static inline void wait_address(void)
{
    uint64_t start_us = time_now_us();

    WAIT_SOON(has_address());
    CHECK(has_address());
    log_info("test", "an address %u ms later", since_ms(start_us));
    strcpy(router, text_at("/net/interfaces/wifi", "gateway"));
    CHECK(router[0]);
}

/* Ends the test if it can't. */
static inline void join(void)
{
    add_network(password);
    CHECK(is_state("connected"));
    if (!is_state("connected"))
        test_end();
    wait_address();
}

/* All that it needs, and nothing of the network's yet. */
static inline void start_net(void)
{
    resolver_init();
    modules_init();
    drivers_start(net_drivers);
    settings_start(); /* without a card */
    open_known();
}

static inline _Noreturn void end_net(void)
{
    CHECK(db_close(known) == OK);
    drivers_stop();
    test_end();
}

#endif

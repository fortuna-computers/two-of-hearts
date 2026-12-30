/* /net/interfaces and /net/settings, from a change to the driver and to the card. With the argument "wrong", the
 * card has settings that can't be right; with "no-card", there is none. */
#include "settings-tests.h"

#include "network-driver.h"
#include "process-tests.h"

#include "build/tests.h"
#include "module.h"
#include "part.h"

#define ETHERNET "/net/interfaces/ethernet"
#define WIFI "/net/interfaces/wifi"
#define SETTINGS "/net/settings"
#define USER "/sd/settings/system"
#define SOON_MS (SOON_US / 1000)
#define NAME_63 "a23456789-b23456789-c23456789-d23456789-e23456789-f23456789-g23"

static Database *ethernet, *net;

/* ---- Help ---- */

/* All in one flush: a text, a whole number after "#", or a bool. */
typedef struct {
    const char *key, *value;
} Pair;

static Error change(Database *db, const Pair *pairs)
{
    Error e = OK;

    for (; pairs->key && e == OK; pairs++) {
        const char *value = pairs->value;

        if (*value == '#')
            e = db_set_int(db, pairs->key, atoi(value + 1));
        else if (strcmp(value, "true") == 0 || strcmp(value, "false") == 0)
            e = db_set_bool(db, pairs->key, *value == 't');
        else
            e = db_set_text(db, pairs->key, value);
    }
    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}
#define CHANGE(db, ...) change(db, (const Pair[]){ __VA_ARGS__, { 0 } })

static Error remove_key(Database *db, const char *key)
{
    Error e = db_remove(db, key);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static bool bool_is(Database *db, const char *key, bool expected)
{
    bool value = !expected;

    return db_get_bool(db, key, &value) == OK && value == expected;
}

static bool ethernet_is(bool connected, bool automatic, const char *address, const char *gateway,
                        const char *name_server, int64_t prefix)
{
    return bool_is(ethernet, "connected", connected) && bool_is(ethernet, "automatic", automatic) &&
           text_is(ethernet, "address", address) && text_is(ethernet, "gateway", gateway) &&
           text_is(ethernet, "name_server", name_server) && int_of(ethernet, "prefix") == prefix;
}

static bool settings_are(const char *name, bool set_clock, const char *clock_server)
{
    return text_is(net, "name", name) && bool_is(net, "set_clock", set_clock) &&
           text_is(net, "clock_server", clock_server);
}

static Stream *subscribe(Database *db, const char *key)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(db, key, &changes) == OK);
    return changes;
}

/* Waits for it, and takes all that there is. */
static bool hears(Stream *changes)
{
    size_t got;
    bool any = stream_read(changes, NULL, 0, &got, SOON_MS) == OK;

    while (stream_read(changes, NULL, 0, &got, 0) == OK)
        continue;
    return any;
}

static bool saved_text(const char *key, const char *expected)
{
    Database *file;

    if (db_open(USER, OPEN_READ, &file, NULL, 0) != OK)
        return false;
    bool same = text_is(file, key, expected);
    db_abandon(file);
    return same;
}

static Error set_part(const char *name, const char *text)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("net"), name, &value));
    CHECK(value_from_text(value.row, text, &data) == OK);
    return part_value_change(&value, &data);
}

/* ---- /net/interfaces ---- */

static void test_paths(void)
{
    CHECK(strcmp(names_in("/net/interfaces"), "ethernet wifi ") == 0);
    CHECK(strcmp(names_in(ETHERNET), "connected automatic address gateway name_server prefix ") == 0);
    CHECK(strcmp(names_in(SETTINGS), "name set_clock clock_server ") == 0);
    CHECK(open_error("/net/interfaces/eth", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/interfaces/ethernet-and-a-long-name", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(ETHERNET "/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(open_error(SETTINGS "/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(open_error(ETHERNET, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);

    Database *folder = open_db("/net/interfaces", OPEN_READ);
    CHECK(text_is(folder, "ethernet/type", "database") && text_is(folder, "wifi/type", "database"));
    CHECK(db_close(folder) == OK);
}

static void test_automatic(void)
{
    Stream *address = subscribe(ethernet, "address"), *connected = subscribe(ethernet, "connected");

    CHECK(ethernet_is(false, true, "", "", "", 0));
    set_ethernet(true);
    CHECK(hears(address) && hears(connected));
    CHECK(ethernet_is(true, true, "10.0.0.100", "10.0.0.1", "10.0.0.2", 24));
    set_ethernet(false);
    CHECK(hears(address) && hears(connected) && ethernet_is(false, true, "", "", "", 0));
    CHECK(stream_close(address) == OK && stream_close(connected) == OK);
}

/* Only to read: its fixed address belongs to each network. */
static void test_wifi(void)
{
    Database *wifi = open_db(WIFI, OPEN_WRITE);

    CHECK(bool_is(wifi, "connected", true) && text_is(wifi, "address", ""));
    CHECK(CHANGE(wifi, { "automatic", "false" }) == ERROR_FILE_READ_ONLY);
    CHECK(CHANGE(wifi, { "address", "10.0.0.7" }) == ERROR_FILE_READ_ONLY && was_told(""));
    CHECK(db_close(wifi) == OK);
}

static void test_refused(void)
{
    static const char *const wrong[] = { "", "x", "example.com", "localhost", "10.0.0", "10.0.0.256", "10.0.0.5:80",
                                         "::1", "0.0.0.0", "10.0.0.5 " };

    /* While automatic. */
    CHECK(CHANGE(ethernet, { "address", "10.0.0.7" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "prefix", "#24" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "gateway", "10.0.0.7" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "true" }, { "name_server", "10.0.0.7" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "false" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", "10.0.0.7" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "false" }, { "prefix", "#24" }) == ERROR_BAD_REQUEST);

    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", wrong[i] }, { "prefix", "#24" }) ==
              ERROR_BAD_REQUEST);
        if (*wrong[i])
            CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", "10.0.0.7" }, { "prefix", "#24" },
                         { i % 2 ? "gateway" : "name_server", wrong[i] }) == ERROR_BAD_REQUEST);
    }
    CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", "10.0.0.7" }, { "prefix", "#0" }) ==
          ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", "10.0.0.7" }, { "prefix", "#31" }) ==
          ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "#1" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", "#7" }, { "prefix", "#24" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(ethernet, { "connected", "true" }) == ERROR_NOT_SUPPORTED);
    CHECK(CHANGE(ethernet, { "none", "x" }) == ERROR_NOT_FOUND);
    CHECK(remove_key(ethernet, "address") == ERROR_NOT_SUPPORTED);
    CHECK(ethernet_is(false, true, "", "", "", 0) && was_told(""));

    set_told_error(ERROR_NO_MEMORY); /* the driver's own refusal */
    CHECK(CHANGE(ethernet, { "automatic", "false" }, { "address", "10.0.0.7" }, { "prefix", "#24" }) ==
          ERROR_NO_MEMORY);
    set_told_error(OK);
    CHECK(ethernet_is(false, true, "", "", "", 0) && was_told("ethernet=10.0.0.7/24 "));
}

static void test_fixed(void)
{
    set_ethernet(true);
    WAIT_SOON(bool_is(ethernet, "connected", true));
    CHECK(CHANGE(ethernet, { "automatic", "false" }) == OK); /* what the router gave stays */
    CHECK(ethernet_is(true, false, "10.0.0.100", "10.0.0.1", "10.0.0.2", 24));
    CHECK(CHANGE(ethernet, { "address", "10.0.0.9" }) == OK && CHANGE(ethernet, { "prefix", "#30" }) == OK);
    CHECK(CHANGE(ethernet, { "gateway", "" }, { "name_server", "9.9.9.9" }) == OK);
    CHECK(ethernet_is(true, false, "10.0.0.9", "", "9.9.9.9", 30));
    CHECK(CHANGE(ethernet, { "address", "" }) == ERROR_BAD_REQUEST);
    CHECK(was_told("ethernet=10.0.0.100/24 ethernet=10.0.0.9/24 ethernet=10.0.0.9/30 ethernet=10.0.0.9/30 "));

    CHECK(try_put(ETHERNET, "connected = true\nautomatic = false\naddress = \"10.0.0.8\"\ngateway = \"10.0.0.1\"\n"
                            "name_server = \"\"\nprefix = 16\n") == OK);
    CHECK(ethernet_is(true, false, "10.0.0.8", "10.0.0.1", "", 16) && was_told("ethernet=10.0.0.8/16 "));
    WAIT_SOON(saved_text("net/ethernet_address", "10.0.0.8"));
    CHECK(saved_text("net/ethernet_address", "10.0.0.8") && saved_text("net/ethernet_gateway", "10.0.0.1"));
}

/* The name comes first. */
static void test_restart(void)
{
    Stream *changes = subscribe(ethernet, "connected");

    CHECK(driver_restart(&fake_driver.common) == OK);
    CHECK(hears(changes));
    WAIT_SOON(text_is(ethernet, "address", "10.0.0.8"));
    CHECK(ethernet_is(false, false, "10.0.0.8", "10.0.0.1", "", 16));
    CHECK(was_told("name=heart-3 ethernet=10.0.0.8/16 "));
    CHECK(stream_close(changes) == OK);
}

static void test_automatic_again(void)
{
    CHECK(CHANGE(ethernet, { "automatic", "true" }) == OK && ethernet_is(false, true, "", "", "", 0));
    CHECK(was_told("ethernet=automatic "));
    WAIT_SOON(saved_text("net/ethernet_address", ""));
    CHECK(saved_text("net/ethernet_address", ""));
}

/* ---- /net/settings ---- */

static void test_settings(void)
{
    static const char *const wrong_names[] = { "", NAME_63 "4", "a_b", "a-", "-a", "a.b" };
    static const char *const wrong_servers[] = { "", "a b", "x:0", "x:65536", ":123", "[::1]" };
    static const char *const servers[] = { "x", "10.0.0.5", "10.0.0.5:1123", "[::1]:123", "::1", "pool.ntp.org" };

    CHECK(settings_are("heart-2", false, "10.0.0.5:1123"));
    for (size_t i = 0; i < sizeof wrong_names / sizeof wrong_names[0]; i++)
        CHECK(CHANGE(net, { "clock_server", "x" }, { "name", wrong_names[i] }) == ERROR_BAD_REQUEST);
    for (size_t i = 0; i < sizeof wrong_servers / sizeof wrong_servers[0]; i++)
        CHECK(CHANGE(net, { "name", "x" }, { "clock_server", wrong_servers[i] }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(net, { "name", "#1" }) == ERROR_BAD_REQUEST && CHANGE(net, { "set_clock", "#1" }) == ERROR_BAD_REQUEST);
    CHECK(CHANGE(net, { "none", "x" }) == ERROR_NOT_FOUND && remove_key(net, "name") == ERROR_NOT_SUPPORTED);
    CHECK(settings_are("heart-2", false, "10.0.0.5:1123") && was_told(""));
    set_told_error(ERROR_BAD_REQUEST); /* a driver that takes less */
    CHECK(CHANGE(net, { "name", NAME_63 }, { "set_clock", "true" }) == ERROR_BAD_REQUEST);
    set_told_error(OK);
    CHECK(settings_are("heart-2", false, "10.0.0.5:1123") && was_told("name=" NAME_63 " "));

    for (size_t i = 0; i < sizeof servers / sizeof servers[0]; i++)
        CHECK(CHANGE(net, { "clock_server", servers[i] }) == OK && text_is(net, "clock_server", servers[i]));
    CHECK(was_told(""));
    CHECK(CHANGE(net, { "name", NAME_63 }) == OK && was_told("name=" NAME_63 " "));
    CHECK(CHANGE(net, { "name", "heart-3" }, { "set_clock", "true" }) == OK && was_told("name=heart-3 "));
    CHECK(settings_are("heart-3", true, "pool.ntp.org"));
    WAIT_SOON(saved_text("net/name", "heart-3"));
    CHECK(saved_text("net/name", "heart-3"));
}

/* As `set net.name x` in kshell. */
static void test_part(void)
{
    Stream *changes = subscribe(net, "");
    PartValue value;
    ValueData first[3];

    CHECK(set_part("name", "a_b") == ERROR_BAD_REQUEST && set_part("clock_server", "a b") == ERROR_BAD_REQUEST);
    CHECK(set_part("name", "heart-4") == OK && hears(changes) && was_told("name=heart-4 "));
    CHECK(set_part("set_clock", "no") == OK && hears(changes));
    CHECK(set_part("clock_server", "x:1") == OK && hears(changes));
    CHECK(settings_are("heart-4", false, "x:1") && stream_close(changes) == OK);
    CHECK(part_value_find(part_find("net"), "interfaces", &value));
    CHECK(part_value_item(&value, 1, first, 3) == ITEM_OK && strcmp(first[0].text, "wifi") == 0 && first[1].boolean);
    CHECK(part_value_item(&value, 2, first, 3) == ITEM_NONE);
}

/* ---- The other cards ---- */

static void test_no_card(void)
{
    static const char line[] = "settings: ERROR: net/name not saved: no card to save the settings on\n";

    CHECK(settings_are("two-of-hearts", true, "pool.ntp.org") && CHANGE(net, { "name", "alone" }) == OK);
    WAIT_SOON(logged(line) == 1);
    CHECK(logged(line) == 1 && text_is(net, "name", "alone"));
}

static void test_wrong(void)
{
    CHECK(settings_are("two-of-hearts", true, "pool.ntp.org") && ethernet_is(false, true, "", "", "", 0));
    CHECK(logged("net: ERROR: net/name ignored: \"a_b\" isn't right\n") == 1);
    CHECK(logged("settings: ERROR: net/set_clock ignored: ") == 1);
    CHECK(logged("net: ERROR: net/clock_server ignored: \"x:y\" isn't right\n") == 1);
    CHECK(logged("net: ERROR: net/ethernet_gateway isn't right: the router gives Ethernet's address\n") == 1);
}

static void test_stack(void)
{
    static ThreadInfo list[32];
    bool found = false;
    size_t count = threads_list(list, 32);

    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "net") == 0) {
            found = true;
            log_info("test", "net used %u of the %u bytes of its stack", (unsigned)list[i].stack_used,
                     (unsigned)list[i].stack);
            CHECK(list[i].stack_used <= list[i].stack * 3 / 4);
        }
    CHECK(found);
}

/* ---- Without a driver ---- */

/* It goes away for good. Who has the database open sees that nothing is connected. */
static void test_driver_gone(void)
{
    Database *folder = open_db("/net/interfaces", OPEN_READ);
    Stream *changes = subscribe(folder, "ethernet");

    set_ethernet(true);
    WAIT_SOON(bool_is(ethernet, "connected", true));
    drivers_stop();
    CHECK(hears(changes) && bool_is(ethernet, "connected", false));
    CHECK(CHANGE(ethernet, { "automatic", "true" }) == ERROR_GONE);
    CHECK(CHANGE(net, { "name", "later" }) == OK && text_is(net, "name", "later"));
    CHECK(stream_close(changes) == OK && db_close(folder) == OK);
}

static void no_driver(void)
{
    CHECK(strcmp(names_in("/net/interfaces"), "") == 0);
    CHECK(open_error(ETHERNET, OPEN_READ) == ERROR_FILE_NOT_FOUND);
}

void kernel_main(void)
{
    static Driver *const all[] = { &driver.common, &fake_driver.common, NULL };
    bool with_card = strcmp(test_argument, "no-card") != 0, wrong = strcmp(test_argument, "wrong") == 0;

    lock_init(&fake_lock);
    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = with_card;
    resolver_init();
    modules_init();
    no_driver();
    drivers_start(all);
    fs_start();
    if (with_card) {
        create("/sd", "settings", NULL);
        put_file(USER, wrong ? "[net]\nname = \"a_b\"\nset_clock = 5\nclock_server = \"x:y\"\n"
                               "ethernet_address = \"10.0.0.5\"\nethernet_gateway = \"router\"\n"
                             : "[net]\nname = \"heart-2\"\nset_clock = false\nclock_server = \"10.0.0.5:1123\"\n"
                               "ethernet_address = \"10.0.0.5\"\n");
    }

    /* Before the settings: the defaults, which the driver isn't told. */
    ethernet = open_db(ETHERNET, OPEN_WRITE);
    net = open_db(SETTINGS, OPEN_WRITE);
    CHECK(settings_are("two-of-hearts", true, "pool.ntp.org") && ethernet_is(false, true, "", "", "", 0));
    CHECK(was_told(""));

    settings_start();
    const char *expected = !with_card || wrong ? "name=two-of-hearts ethernet=automatic "
                                               : "name=heart-2 ethernet=10.0.0.5/24 ";
    WAIT_SOON(tells(expected));
    CHECK(was_told(expected));
    if (wrong) {
        test_wrong();
    } else if (with_card) {
        WAIT_SOON(text_is(ethernet, "address", "10.0.0.5"));
        CHECK(ethernet_is(false, false, "10.0.0.5", "", "", 24));
        CHECK(CHANGE(ethernet, { "automatic", "true" }) == OK && was_told("ethernet=automatic "));
        test_paths();
        test_automatic();
        test_wifi();
        test_refused();
        test_settings();
        test_fixed();
        test_restart();
        test_automatic_again();
        test_part();
    } else {
        test_no_card();
    }
    test_stack();
    test_driver_gone();
    CHECK(db_close(ethernet) == OK && db_close(net) == OK);
    test_end();
}

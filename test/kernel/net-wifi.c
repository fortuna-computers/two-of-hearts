/* /net/wifi: joining, coming back, and what is nearby, with a Wi-Fi and a time that do what the test says. */
#include "settings-tests.h"

#include "network-driver.h"
#include "process-tests.h"
#include "wifi-driver.h"

#include "module.h"
#include "net/internal.h"
#include "net/wifi.h"
#include "part.h"

#define KNOWN "/net/wifi/known"
#define NEARBY "/net/wifi/nearby"
#define SETTINGS "/net/wifi/settings"
#define USER "/sd/settings/system"
#define SOON_MS (SOON_US / 1000)
#define LONG_NAME "12345678901234567890123456789012" /* 32 */
#define LONG_PASSWORD LONG_NAME "1234567890123456789012345678901" /* 63 */

/* In all the passwords, to look for them where they can't be. */
#define SECRET "s3cr3t"

static Database *known, *settings;

/* ---- Help ---- */

static Lock time_lock;
static uint64_t test_us = 1000000;

static uint64_t give_time(void)
{
    lock(&time_lock);
    uint64_t now = test_us;
    unlock(&time_lock);
    return now;
}

static void pass_ms(uint32_t ms)
{
    lock(&time_lock);
    test_us += ms * UINT64_C(1000);
    unlock(&time_lock);
    net_wifi_wake();
}

/* Adds a network, or gives it another password. NULL: none. */
static Error add(const char *name, const char *password)
{
    char key[80];
    Error e = type_error(known, name) == OK ? OK : db_set_empty(known, name, DB_OBJECT);

    snprintf(key, sizeof key, "%s/password", name);
    if (e == OK && password)
        e = db_set_text(known, key, password);
    if (e == OK)
        e = db_flush(known);
    if (e != OK)
        db_undo(known);
    return e;
}

static Error forget(const char *name)
{
    Error e = db_remove(known, name);

    if (e == OK)
        e = db_flush(known);
    if (e != OK)
        db_undo(known);
    return e;
}

static Error set_bool(Database *db, const char *key, bool value)
{
    Error e = db_set_bool(db, key, value);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static Error set_text(Database *db, const char *key, const char *value)
{
    Error e = db_set_text(db, key, value);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static bool state_is(const char *name, const char *expected)
{
    char key[80];

    snprintf(key, sizeof key, "%s/state", name);
    return text_is(known, key, expected);
}

#define STATE(name, expected)                  \
    do {                                       \
        WAIT_SOON(state_is(name, expected));   \
        CHECK(state_is(name, expected));       \
    } while (0)

/* What the thread is doing, as in the part. */
static bool thread_is(WifiState expected)
{
    lock(&net_lock);
    bool same = wifi_state == expected;
    unlock(&net_lock);
    return same;
}

#define THREAD(expected)                \
    do {                                \
        WAIT_SOON(thread_is(expected)); \
        CHECK(thread_is(expected));     \
    } while (0)

static bool any_nearby(void)
{
    lock(&net_lock);
    bool any = nearby_networks != NULL;
    unlock(&net_lock);
    return any;
}

static bool hears(Stream *changes)
{
    size_t got;
    bool any = stream_read(changes, NULL, 0, &got, SOON_MS) == OK;

    while (stream_read(changes, NULL, 0, &got, 0) == OK)
        continue;
    return any;
}

/* Joins a new one, whatever is connected. */
static void join_new(const char *name, const char *password, const char *expected_calls)
{
    CHECK(add(name, password) == OK);
    CALLED(expected_calls);
    STATE(name, "joining");
    answer(OK);
    STATE(name, "connected");
}

/* Forgets all, from any state in which the radio is on. */
static void forget_all(void)
{
    lock(&net_lock);
    while (known_networks) {
        char key[WIFI_KEY_SIZE];

        wifi_key(known_networks->name, key);
        unlock(&net_lock);
        Error e = forget(key);
        CHECK(e == OK);
        if (e != OK)
            test_end();
        lock(&net_lock);
    }
    unlock(&net_lock);
    THREAD(WIFI_IDLE);
    WAIT_SOON(!is_searching());
    CHECK(!is_searching());
    forget_calls();
}

/* ---- The start ---- */

static void test_paths(void)
{
    CHECK(strcmp(names_in("/net"), "interfaces names ping tcp udp wifi settings ") == 0);
    CHECK(strcmp(names_in("/net/wifi"), "known nearby settings ") == 0);
    CHECK(strcmp(names_in(KNOWN), "") == 0 && strcmp(names_in(SETTINGS), "on country ") == 0);
    CHECK(open_error("/net/wifi/x", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error("/net/wifi/know", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(KNOWN "/x", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(open_error(KNOWN, OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
}

/* ---- What is refused ---- */

static void test_refused(void)
{
    CHECK(add(LONG_NAME "3", NULL) == ERROR_BAD_REQUEST);
    CHECK(add("~2", NULL) == ERROR_BAD_REQUEST); /* empty */
    CHECK(add("two\nlines", NULL) == ERROR_BAD_REQUEST);
    CHECK(add("home", LONG_PASSWORD "4") == ERROR_BAD_REQUEST);
    CHECK(set_text(known, "home", "x") == ERROR_BAD_REQUEST);

    CHECK(db_set_empty(known, "home", DB_LIST) == OK && db_flush(known) == ERROR_BAD_REQUEST);
    db_undo(known);
    CHECK(db_set_empty(known, "home", DB_OBJECT) == OK && db_set_int(known, "home/password", 5) == OK);
    CHECK(db_flush(known) == ERROR_BAD_REQUEST);
    db_undo(known);
    CHECK(db_set_empty(known, "home", DB_OBJECT) == OK && db_set_text(known, "home/state", "connected") == OK);
    CHECK(db_flush(known) == ERROR_BAD_REQUEST);
    db_undo(known);
    CHECK(db_set_empty(known, "home", DB_OBJECT) == OK && db_set_empty(known, "work", DB_OBJECT) == OK);
    CHECK(db_flush(known) == ERROR_BAD_REQUEST);
    db_undo(known);
    CHECK(update(KNOWN, (DbChange[]){ { .action = DB_REMOVE, .key = "home" }, { 0 } }) == ERROR_NOT_FOUND);
    CHECK(update(KNOWN, (DbChange[]){ { .action = DB_MOVE, .key = "home", .new_key = "work" }, { 0 } }) ==
          ERROR_NOT_SUPPORTED);
    CHECK(strcmp(names_in(KNOWN), "") == 0 && was_called(""));

    /* Made and taken back in the same flush. */
    CHECK(update(KNOWN, (DbChange[]){ { .action = DB_SET, .key = "home", .value.type = DB_OBJECT },
                                      { .action = DB_REMOVE, .key = "home" }, { 0 } }) == OK);
    CHECK(strcmp(names_in(KNOWN), "") == 0 && was_called(""));
}

/* ---- First joins ---- */

static void test_first(void)
{
    Stream *changes;
    bool saved = true;
    int64_t signal = 0;

    CHECK(db_subscribe(known, "", &changes) == OK);
    CHECK(add("home", SECRET) == OK && hears(changes));
    CALLED("join=home/" SECRET " ");
    CHECK(strcmp(names_in(KNOWN), "home ") == 0 && state_is("home", "joining"));
    CHECK(add("work", SECRET) == ERROR_IN_USE && add("home", SECRET) == ERROR_IN_USE);
    answer(OK);
    CHECK(hears(changes));
    STATE("home", "connected");
    CHECK(was_told("wifi=automatic "));
    CHECK(db_get_int(known, "home/signal", &signal) == OK && signal == fake_signal);
    CHECK(db_get_bool(known, "home/saved", &saved) == OK && !saved);
    CHECK(type_error(known, "home/password") == ERROR_NOT_FOUND && type_error(known, "home/error") == ERROR_NOT_FOUND);
    CHECK(set_text(known, "home/state", "away") == ERROR_BAD_REQUEST);
    CHECK(db_remove(known, "home/state") != OK || db_flush(known) == ERROR_BAD_REQUEST);
    db_undo(known);

    /* An open one, with a name that a key has to write in another way. It leaves the first. */
    join_new("a~1b~0", NULL, "left join=a/b~ ");
    CHECK(state_is("home", "away") && type_error(known, "home/signal") == ERROR_NOT_FOUND);
    CHECK(file_is(KNOWN, "[home]\nstate = \"away\"\nsaved = false\n\n"
                         "[\"a/b~\"]\nstate = \"connected\"\nsaved = false\nsignal = -50\n"));
    CHECK(stream_close(changes) == OK);
    forget_all();

    join_new(LONG_NAME, LONG_PASSWORD, "join=" LONG_NAME "/" LONG_PASSWORD " ");
    forget_all();
}

static void test_wrong_password(void)
{
    /* Twice, and then it was only a weak signal. */
    CHECK(add("home", SECRET "1") == OK);
    CALLED("join=home/" SECRET "1 ");
    answer(ERROR_WIFI_WRONG_PASSWORD);
    CALLED("join=home/" SECRET "1 ");
    CHECK(state_is("home", "joining"));
    answer(ERROR_WIFI_WRONG_PASSWORD);
    CALLED("join=home/" SECRET "1 ");
    answer(OK);
    STATE("home", "connected");

    /* Three times, and back to the first. */
    CHECK(add("work", SECRET "2") == OK);
    CALLED("left join=work/" SECRET "2 ");
    for (int i = 0; i < 2; i++) {
        answer(ERROR_WIFI_WRONG_PASSWORD);
        CALLED("join=work/" SECRET "2 ");
    }
    answer(ERROR_WIFI_WRONG_PASSWORD);
    CALLED("join=home/" SECRET "1 ");
    CHECK(state_is("work", "failed") && text_is(known, "work/error", "wrong password") && state_is("home", "joining"));
    answer(OK);
    STATE("home", "connected");

    /* A failed one is tried again with another password, or without. */
    CHECK(add("work", SECRET "3") == OK);
    CALLED("left join=work/" SECRET "3 ");
    CHECK(state_is("work", "joining") && type_error(known, "work/error") == ERROR_NOT_FOUND);
    answer(ERROR_WIFI_NOT_IN_RANGE); /* at once */
    CALLED("join=home/" SECRET "1 ");
    CHECK(state_is("work", "failed") && text_is(known, "work/error", "network not in range"));
    answer(ERROR_WIFI_NOT_IN_RANGE); /* the old one isn't there any more either */
    STATE("home", "away");
    CHECK(state_is("work", "failed"));
    forget_all();
}

static void test_replaced_password(void)
{
    join_new("home", SECRET "1", "join=home/" SECRET "1 ");
    CHECK(add("home", SECRET "2") == OK);
    CALLED("left join=home/" SECRET "2 ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=home/" SECRET "1 ");
    CHECK(state_is("home", "failed")); /* until the old one works again */
    answer(OK);
    STATE("home", "connected");
    CHECK(type_error(known, "home/error") == ERROR_NOT_FOUND);

    CHECK(add("home", SECRET "3") == OK);
    CALLED("left join=home/" SECRET "3 ");
    answer(OK);
    STATE("home", "connected");
    drop();
    CALLED("search ");
    hear("home", -60);
    pass_ms(4000);
    CALLED("stop join=home/" SECRET "3 ");
    answer(OK);
    STATE("home", "connected");
    forget_all();
}

/* The driver refuses the call itself. */
static void test_join_refused(void)
{
    set_wifi_errors(OK, OK, ERROR_NO_MEMORY);
    CHECK(add("home", SECRET) == OK);
    CALLED("join=home/" SECRET " ");
    STATE("home", "failed");
    CHECK(text_is(known, "home/error", error_text(ERROR_NO_MEMORY)));
    set_wifi_errors(OK, OK, OK);
    forget_all();
}

static void test_no_answer(void)
{
    CHECK(add("home", SECRET) == OK);
    CALLED("join=home/" SECRET " ");
    pass_ms(34999);
    thread_sleep(20);
    CHECK(state_is("home", "joining") && was_called(""));
    pass_ms(1);
    CALLED("left ");
    STATE("home", "failed");
    CHECK(logged("net: ERROR: Wi-Fi: no answer about home\n") == 1);
    forget_all();
}

static void test_many(void)
{
    char name[8], names_of_failed[64] = "";

    /* The ninth that fails takes the place of the first. */
    for (int i = 0; i < 9; i++) {
        snprintf(name, sizeof name, "bad%d", i);
        CHECK(add(name, NULL) == OK);
        WAIT_SOON(is_joining());
        answer(ERROR_WIFI_NOT_IN_RANGE);
        STATE(name, "failed");
        if (i > 0)
            strcat(strcat(names_of_failed, name), " ");
    }
    WAIT_SOON(strcmp(names_in(KNOWN), names_of_failed) == 0);
    CHECK(strcmp(names_in(KNOWN), names_of_failed) == 0);
    forget_all();

    for (int i = 0; i < 32; i++) {
        snprintf(name, sizeof name, "n%d", i);
        CHECK(add(name, NULL) == OK);
        WAIT_SOON(is_joining());
        answer(OK);
        STATE(name, "connected");
    }
    CHECK(add("more", NULL) == ERROR_NO_MEMORY);
    CHECK(add("n31", SECRET) == OK); /* it is there already */
    WAIT_SOON(is_joining());
    answer(OK);
    STATE("n31", "connected");

    /* One goes and another comes, in one flush. */
    forget_calls();
    CHECK(db_remove(known, "n0") == OK && db_set_empty(known, "more", DB_OBJECT) == OK && db_flush(known) == OK);
    CALLED("left join=more ");
    answer(OK);
    STATE("more", "connected");
    CHECK(type_error(known, "n0") == ERROR_NOT_FOUND);

    /* The present one last, so that no other is looked for. */
    for (int i = 1; i < 32; i++) {
        snprintf(name, sizeof name, "n%d", i);
        CHECK(forget(name) == OK);
    }
    CHECK(state_is("more", "connected") && was_called(""));
    forget_all();
}

/* ---- Coming back ---- */

/* From connected to "home". No network is found, so the last one used is tried each time. */
static void expect_waits(void)
{
    static const int waits[] = { 1, 2, 4, 8, 16, 32, 60, 60 };

    for (size_t i = 0; i < sizeof waits / sizeof waits[0]; i++) {
        CALLED("search ");
        pass_ms(4000);
        CALLED("stop join=home/" SECRET " ");
        answer(ERROR_WIFI_NOT_IN_RANGE);
        THREAD(WIFI_WAITING);
        pass_ms(waits[i] * 1000 - 1);
        thread_sleep(5);
        CHECK(was_called("") && state_is("home", "away"));
        pass_ms(1);
    }
}

static void test_drop(void)
{
    static const char refused[] = "net: ERROR: Wi-Fi: home not joined: network not in range\n";
    unsigned before = logged(refused);

    join_new("home", SECRET, "join=home/" SECRET " ");
    drop();
    expect_waits();
    CHECK(logged("net: Wi-Fi: lost home\n") >= 1);
    CHECK(logged(refused) == before + 1); /* not each time */

    /* Success: from 1 s again. It is a wrong password only for a while. */
    CALLED("search ");
    hear("home", -60);
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(ERROR_WIFI_WRONG_PASSWORD);
    THREAD(WIFI_WAITING);
    CHECK(state_is("home", "away"));
    pass_ms(60000);
    CALLED("search ");
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(OK);
    STATE("home", "connected");
    drop();
    CALLED("search ");
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    THREAD(WIFI_WAITING);
    pass_ms(1000);
    CALLED("search ");
    forget_all();
}

static void test_choice(void)
{
    join_new("far", SECRET "1", "join=far/" SECRET "1 ");
    join_new("near", SECRET "2", "left join=near/" SECRET "2 ");
    join_new("gone", SECRET "3", "left join=gone/" SECRET "3 ");
    drop();
    CALLED("search ");
    hear("far", -80);
    hear("near", -40);
    hear("stranger", -30);
    pass_ms(4000);
    CALLED("stop join=near/" SECRET "2 ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=far/" SECRET "1 ");
    CHECK(state_is("near", "away"));
    answer(ERROR_WIFI_NOT_IN_RANGE); /* and not "gone", which can't be hidden among so many */
    THREAD(WIFI_WAITING);
    pass_ms(1000);
    CALLED("search ");
    hear("far", -80);
    pass_ms(4000);
    CALLED("stop join=far/" SECRET "1 ");
    answer(OK);
    STATE("far", "connected");

    /* The present one is removed: another is chosen. */
    CHECK(forget("far") == OK);
    CALLED("left search ");
    hear("near", -40);
    pass_ms(4000);
    CALLED("stop join=near/" SECRET "2 ");
    answer(OK);
    STATE("near", "connected");
    forget_all();
}

static void test_removed(void)
{
    join_new("home", SECRET, "join=home/" SECRET " ");

    /* During its first join: back to the one before. */
    CHECK(add("work", SECRET "2") == OK);
    CALLED("left join=work/" SECRET "2 ");
    CHECK(forget("work") == OK);
    CALLED("left join=home/" SECRET " ");
    CHECK(forget("home") == OK); /* while it goes back */
    CALLED("left ");
    THREAD(WIFI_IDLE);

    /* Replaced by another in the same flush, during the first join. The way back stays. */
    join_new("home", SECRET, "join=home/" SECRET " ");
    CHECK(add("work", SECRET "2") == OK);
    CALLED("left join=work/" SECRET "2 ");
    CHECK(db_remove(known, "work") == OK && db_set_empty(known, "cafe", DB_OBJECT) == OK && db_flush(known) == OK);
    CALLED("left join=cafe ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("join=home/" SECRET " ");
    answer(OK);
    STATE("home", "connected");

    /* While choosing, and while waiting. */
    CHECK(forget("cafe") == OK);
    drop();
    CALLED("search ");
    CHECK(forget("home") == OK);
    CALLED("stop ");
    THREAD(WIFI_IDLE);
    join_new("home", SECRET, "join=home/" SECRET " ");
    drop();
    CALLED("search ");
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    THREAD(WIFI_WAITING);
    CHECK(forget("home") == OK);
    THREAD(WIFI_IDLE);
    CHECK(was_called(""));
}

/* ---- The radio ---- */

static bool saved_country_is(const char *expected)
{
    Database *file;

    if (db_open(USER, OPEN_READ, &file, NULL, 0) != OK)
        return false;
    bool same = text_is(file, "net/wifi_country", expected);
    db_abandon(file);
    return same;
}

static void test_settings(void)
{
    static const char *const wrong[] = { "b", "br", "BRA", "B1" };
    bool on = false;

    CHECK(db_get_bool(settings, "on", &on) == OK && on && text_is(settings, "country", ""));
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++)
        CHECK(set_text(settings, "country", wrong[i]) == ERROR_BAD_REQUEST);
    CHECK(set_text(settings, "on", "x") == ERROR_BAD_REQUEST && set_bool(settings, "country", true) == ERROR_BAD_REQUEST);
    CHECK(set_bool(settings, "none", true) == ERROR_NOT_FOUND);
    CHECK(db_remove(settings, "country") == OK && db_flush(settings) == ERROR_NOT_SUPPORTED);
    db_undo(settings);
    CHECK(was_called(""));

    /* It joins again after a new country. */
    join_new("home", SECRET, "join=home/" SECRET " ");
    CHECK(set_text(settings, "country", "BR") == OK);
    CALLED("off country=BR on search ");
    CHECK(state_is("home", "away"));
    hear("home", -40);
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(OK);
    STATE("home", "connected");
    WAIT_SOON(saved_country_is("BR"));
    CHECK(saved_country_is("BR"));
    CHECK(set_text(settings, "country", "BR") == OK && set_text(settings, "country", "") == OK);
    thread_sleep(20);
    CHECK(was_called("") && state_is("home", "connected"));
    forget_all();
}

static void turn_off(void)
{
    CHECK(set_bool(settings, "on", false) == OK);
    THREAD(WIFI_OFF);
    CHECK(strcmp(names_in(NEARBY), "") == 0 && add("other", NULL) == ERROR_BAD_REQUEST);
}

static void test_off(void)
{
    /* Connected. */
    join_new("home", SECRET, "join=home/" SECRET " ");
    turn_off();
    CALLED("off ");
    CHECK(state_is("home", "away"));
    CHECK(set_bool(settings, "on", true) == OK);

    /* Choosing. */
    CALLED("on search ");
    turn_off();
    CALLED("off ");
    CHECK(set_bool(settings, "on", true) == OK);

    /* Joining, and waiting. */
    CALLED("on search ");
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    turn_off();
    CALLED("off ");
    CHECK(state_is("home", "away") && set_bool(settings, "on", true) == OK);
    CALLED("on search ");
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    THREAD(WIFI_WAITING);
    turn_off();
    CALLED("off ");
    CHECK(set_bool(settings, "on", true) == OK);
    CALLED("on search ");

    /* A first join goes on when the radio is on again. A failed one stays so. */
    CHECK(add("bad", NULL) == OK);
    CALLED("stop join=bad ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    CALLED("search ");
    CHECK(add("work", SECRET "2") == OK);
    CALLED("stop join=work/" SECRET "2 ");
    turn_off();
    CALLED("off ");
    CHECK(state_is("work", "away") && state_is("bad", "failed"));
    CHECK(set_bool(settings, "on", true) == OK);
    WAIT_SOON(is_joining());
    CHECK(state_is("work", "joining"));
    answer(OK);
    STATE("work", "connected");
    forget_all();

    /* The driver can't. It is tried again after a minute. */
    turn_off();
    set_wifi_errors(ERROR_NO_ANSWER, OK, OK);
    CALLED("off ");
    CHECK(set_bool(settings, "on", true) == OK);
    CALLED("on ");
    set_wifi_errors(OK, OK, OK);
    pass_ms(59999);
    thread_sleep(20);
    CHECK(was_called(""));
    pass_ms(1);
    CALLED("on ");
    THREAD(WIFI_IDLE);
}

/* ---- Nearby ---- */

static void test_nearby(void)
{
    Stream *changes;
    int64_t signal = 0;
    bool needs = false;
    char name[8];
    Database *one = open_db(NEARBY, OPEN_READ), *other = open_db(NEARBY, OPEN_WRITE);

    CALLED("search ");
    CHECK(db_subscribe(one, "", &changes) == OK);
    hear("home", -60);
    CHECK(hears(changes));
    hear("home", -60); /* nothing new */
    hear("cafe", -71);
    hear("", -40);          /* hidden */
    hear("\xff\xfe", -40);  /* not text */
    hear("a\nb", -40);
    CHECK(strcmp(names_in(NEARBY), "home cafe ") == 0 && was_called(""));
    CHECK(db_get_int(one, "home/signal", &signal) == OK && signal == -60);
    CHECK(db_get_bool(one, "home/needs_password", &needs) == OK && needs);
    CHECK(db_get_bool(one, "cafe/needs_password", &needs) == OK && !needs);
    CHECK(type_error(one, "home/x") == ERROR_NOT_FOUND && type_error(one, "work") == ERROR_NOT_FOUND);
    CHECK(db_set_empty(other, "work", DB_OBJECT) == ERROR_FILE_READ_ONLY);

    /* It goes on, for as long as one has it open. */
    end_search();
    CALLED("search ");
    CHECK(db_close(other) == OK);
    pass_ms(30000);
    hear("cafe", -71);
    CHECK(hears(changes));
    pass_ms(29999);
    thread_sleep(20);
    CHECK(strcmp(names_in(NEARBY), "home cafe ") == 0);
    pass_ms(1);
    CHECK(hears(changes)); /* 60 s of silence */
    CHECK(strcmp(names_in(NEARBY), "cafe ") == 0 && was_called(""));

    /* The one silent for longest gives its place. */
    pass_ms(1);
    for (int i = 0; i < 64; i++) {
        snprintf(name, sizeof name, "n%d", i);
        hear(name, -50 - i);
    }
    CHECK(type_error(one, "cafe") == ERROR_NOT_FOUND && type_error(one, "n0") == OK && type_error(one, "n63") == OK);
    CHECK(db_close(one) == OK && was_called("")); /* who subscribed still wants it */
    CHECK(stream_close(changes) == OK);
    CALLED("stop ");
    pass_ms(60000);
    WAIT_SOON(!any_nearby());
    CHECK(!any_nearby()); /* also while nobody has it open */
}

/* One search serves both, also when `nearby` is closed in the middle. */
static void test_nearby_and_choice(void)
{
    join_new("home", SECRET, "join=home/" SECRET " ");
    Database *nearby = open_db(NEARBY, OPEN_READ);
    CALLED("search ");
    drop();
    THREAD(WIFI_CHOOSING);
    hear("home", -60);
    pass_ms(4000);
    CALLED("join=home/" SECRET " ");
    answer(OK);
    STATE("home", "connected");
    drop();
    THREAD(WIFI_CHOOSING);
    CHECK(db_close(nearby) == OK);
    thread_sleep(20);
    CHECK(was_called(""));
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(OK);
    STATE("home", "connected");

    /* The driver refuses a search: again after 5 s. */
    set_wifi_errors(OK, ERROR_NO_MEMORY, OK);
    nearby = open_db(NEARBY, OPEN_READ);
    CALLED("search ");
    set_wifi_errors(OK, OK, OK);
    pass_ms(4999);
    thread_sleep(20);
    CHECK(was_called(""));
    pass_ms(1);
    CALLED("search ");
    CHECK(db_close(nearby) == OK);
    CALLED("stop ");
    forget_all();
}

/* ---- The part ---- */

static Error set_part(const char *name, const char *text)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("net"), name, &value));
    CHECK(value_from_text(value.row, text, &data) == OK);
    return part_value_change(&value, &data);
}

static bool part_is(const char *name, const char *expected)
{
    PartValue value;
    ValueData data;
    char text[VALUE_TEXT_SIZE];

    CHECK(part_value_find(part_find("net"), name, &value) && part_value_read(&value, &data) == OK);
    value_to_text(value.row, &data, text, sizeof text);
    return strcmp(text, expected) == 0;
}

static void test_part(void)
{
    Stream *changes;
    PartValue value;
    ValueData first[3];

    join_new("home", SECRET, "join=home/" SECRET " ");
    CHECK(part_is("wifi_state", "connected") && part_is("wifi_network", "home") && part_is("wifi_on", "yes"));
    CHECK(part_value_find(part_find("net"), "wifi_known", &value));
    CHECK(part_value_item(&value, 0, first, 3) == ITEM_OK && strcmp(first[0].text, "home") == 0 &&
          first[1].number == KNOWN_CONNECTED && !first[2].boolean);
    CHECK(part_value_item(&value, 1, first, 3) == ITEM_NONE);
    CHECK(db_subscribe(settings, "", &changes) == OK);
    CHECK(set_part("wifi_country", "x") == ERROR_BAD_REQUEST);
    CHECK(set_part("wifi_on", "no") == OK && hears(changes));
    CALLED("off ");
    CHECK(set_part("wifi_country", "PT") == OK && hears(changes) && text_is(settings, "country", "PT"));
    CHECK(set_part("wifi_on", "yes") == OK);
    CALLED("country=PT on search ");
    CHECK(part_is("wifi_state", "choosing") && stream_close(changes) == OK);
    forget_all();
}

/* ---- The driver restarts ---- */

/* The calls that come before the end of the restart, and those after. */
static void restart(const char *expected)
{
    forget_calls();
    CHECK(driver_restart(&wifi_fake_driver.common) == OK);
    CALLED(expected);
}

static void test_restart(void)
{
    Stream *folder_changes;
    Database *folder = open_db("/net", OPEN_READ);

    CHECK(db_subscribe(folder, "wifi", &folder_changes) == OK);
    join_new("home", SECRET, "join=home/" SECRET " ");
    restart("country=PT on search ");
    CHECK(hears(folder_changes) && state_is("home", "away"));
    restart("country=PT on search "); /* while choosing */
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    restart("country=PT on search "); /* joining */
    pass_ms(4000);
    CALLED("stop join=home/" SECRET " ");
    answer(ERROR_WIFI_NOT_IN_RANGE);
    THREAD(WIFI_WAITING);
    restart("country=PT on search ");

    /* A first join begins again. */
    CHECK(add("work", SECRET "2") == OK);
    CALLED("stop join=work/" SECRET "2 ");
    CHECK(driver_restart(&wifi_fake_driver.common) == OK);
    WAIT_SOON(is_joining());
    STATE("work", "joining");
    answer(OK);
    STATE("work", "connected");

    /* With the radio off, it stays off; and `nearby`, if it is open, goes on. */
    Database *nearby = open_db(NEARBY, OPEN_READ);
    WAIT_SOON(is_searching());
    forget_calls();
    restart("country=PT on search ");
    CHECK(db_close(nearby) == OK);
    turn_off();
    CALLED("off ");
    CHECK(driver_restart(&wifi_fake_driver.common) == OK);
    thread_sleep(20);
    CHECK(was_called(""));
    CHECK(set_bool(settings, "on", true) == OK);
    CALLED("country=PT on search ");
    CHECK(stream_close(folder_changes) == OK && db_close(folder) == OK);
}

static void test_no_device(void)
{
    drivers_stop();
    CHECK(open_error("/net/wifi", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(open_error(KNOWN, OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(strcmp(names_in("/net"), "interfaces names ping tcp udp settings ") == 0);
    CHECK(state_is("home", "away") && add("other", NULL) == ERROR_GONE);
    CHECK(forget("home") == OK && forget("work") == OK);
}

/* ---- The passwords ---- */

static void test_secret(void)
{
    static char text[2048];
    Stream *stream;
    PartValue value;
    ValueData row[3];
    size_t size = 0;

    CHECK(logged("Wi-Fi: joined home") > 0 && logged(SECRET) == 0 && logged(LONG_PASSWORD) == 0);
    join_new("home", SECRET, "join=home/" SECRET " ");
    CHECK(stream_open(KNOWN, OPEN_READ, &stream, 0) == OK);
    CHECK(stream_read(stream, text, sizeof text - 1, &size, 0) == OK);
    text[size] = '\0';
    CHECK(size > 0 && !strstr(text, SECRET) && !strstr(text, "password") && stream_close(stream) == OK);
    CHECK(strcmp(names_in(KNOWN), "home ") == 0);
    for (unsigned i = 0; part_value_at(part_find("net"), i, &value); i++) {
        ValueData data;
        char shown[VALUE_TEXT_SIZE];

        if (value.row->type != VALUE_LIST) {
            CHECK(part_value_read(&value, &data) == OK);
            value_to_text(value.row, &data, shown, sizeof shown);
            CHECK(!strstr(shown, SECRET));
        } else if (value.row->item == known_values) {
            CHECK(part_value_item(&value, 0, row, 3) == ITEM_OK && !strstr(row[0].text, SECRET));
        }
    }
    forget_all();
}

static void test_stack(void)
{
    static ThreadInfo list[32];
    bool found = false;
    size_t count = threads_list(list, 32);

    for (size_t i = 0; i < count && i < 32; i++)
        if (strcmp(list[i].name, "net-wifi") == 0) {
            found = true;
            log_info("test", "net-wifi used %u of the %u bytes of its stack", (unsigned)list[i].stack_used,
                     (unsigned)list[i].stack);
            CHECK(list[i].stack_used <= list[i].stack * 3 / 4);
        }
    CHECK(found);
}

void kernel_main(void)
{
    static Driver *const all[] = { &driver.common, &fake_driver.common, &wifi_fake_driver.common, NULL };

    lock_init(&fake_lock);
    lock_init(&wifi_fake_lock);
    lock_init(&time_lock);
    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = true;
    resolver_init();
    modules_init();
    net_set_time(give_time);
    CHECK(open_error("/net/wifi", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    drivers_start(all);
    fs_start();
    known = open_db(KNOWN, OPEN_WRITE);
    settings = open_db(SETTINGS, OPEN_WRITE);
    thread_sleep(20);
    CHECK(was_called("")); /* it isn't known yet whether the radio should be on */
    settings_start();
    CALLED("on ");
    THREAD(WIFI_IDLE);
    WAIT_SOON(tells("name=two-of-hearts ethernet=automatic "));
    CHECK(was_told("name=two-of-hearts ethernet=automatic "));

    test_paths();
    test_refused();
    test_first();
    test_wrong_password();
    test_replaced_password();
    test_join_refused();
    test_no_answer();
    test_many();
    test_drop();
    test_choice();
    test_removed();
    test_settings();
    test_off();
    test_nearby();
    test_nearby_and_choice();
    test_part();
    test_secret();
    test_restart();
    test_no_device();
    test_stack();
    CHECK(db_close(known) == OK && db_close(settings) == OK);
    test_end();
}

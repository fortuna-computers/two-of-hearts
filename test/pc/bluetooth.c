/* The whole kernel with the emulator's invented peers: searched, paired through /dev/bluetooth, there again after
 * restarts, and forgotten; and at last a start without a keyboard. The computer restarts three times, so this runs four
 * times; PHASE says which one it is. */
#include <stdlib.h>

#include "database.h"
#include "devices/bluetooth.h"
#include "driver.h"
#include "kernel.h"
#include "log.h"
#include "pc.h"
#include "stored.h"
#include "test.h"

#define NEARBY "/dev/bluetooth/nearby"
#define PAIRED "/dev/bluetooth/paired"
#define PHASE "BLUETOOTH_PHASE"
#define MORE_THAN_A_CONNECT_MS 700

#define KEYBOARD "02:00:00:00:00:01"
#define MOUSE "02:00:00:00:00:02"
#define SPEAKER "02:00:00:00:00:03"
#define SIMPLE "02:00:00:00:00:04"

static Driver *const drivers[] = { &nvram_driver.common, &keyboard_driver.common, &mouse_driver.common,
                                   &bt_driver.common, NULL };
static Database *nearby, *paired;

static bool text_is(Database *db, const char *key, const char *expected)
{
    char text[64];

    return db_get_text(db, key, text, sizeof text, NULL) == OK && strcmp(text, expected) == 0;
}

static bool is_missing(Database *db, const char *key)
{
    DbType type;

    return db_get_type(db, key, &type) == ERROR_NOT_FOUND;
}

static Error flush(Error e)
{
    if (e == OK)
        e = db_flush(paired);
    if (e != OK)
        db_undo(paired);
    return e;
}

static Error add(const char *address)
{
    return flush(db_set_empty(paired, address, DB_OBJECT));
}

static Error forget(const char *address)
{
    return flush(db_remove(paired, address));
}

/* As soon as it is found, which needs up to a second after the search goes on. */
static void pair_with(const char *address)
{
    WAIT_SOON(!is_missing(nearby, address));
    CHECK(add(address) == OK);
}

#define WAIT_TEXT(key, expected)                                                                  \
    do {                                                                                          \
        WAIT_SOON(text_is(paired, key, expected));                                                \
        CHECK(text_is(paired, key, expected));                                                    \
    } while (0)

/* Saving comes a little after the change, and before the computer stops. */
static bool saved(uint8_t count)
{
    static uint8_t bytes[NVRAM_VALUE_MAX];
    size_t size;

    return stored_get("bt-paired", bytes, sizeof bytes, &size) == OK && bytes[1] == count;
}

static void open_paired(void)
{
    WAIT_SOON(db_open(PAIRED, OPEN_WRITE, &paired, NULL, 0) == OK);
    CHECK(paired != NULL);
}

static void test_pairing(void)
{
    char number[8] = "";
    int64_t signal = 0;
    bool close = false;

    CHECK(db_open(NEARBY, OPEN_READ, &nearby, NULL, 0) == OK);
    WAIT_SOON(text_is(nearby, SIMPLE "/name", "Test simple keyboard"));
    CHECK(text_is(nearby, KEYBOARD "/name", "Test keyboard") && text_is(nearby, SPEAKER "/kind", "other"));
    CHECK(db_get_int(nearby, MOUSE "/signal", &signal) == OK && signal == -60);
    CHECK(db_get_bool(nearby, MOUSE "/close", &close) == OK && close);

    /* The keyboard types its number by itself. */
    bt_fail_next_pairing();
    pair_with(KEYBOARD);
    WAIT_SOON(db_get_text(paired, KEYBOARD "/number", number, sizeof number, NULL) == OK);
    CHECK(strlen(number) == 6 && strspn(number, "0123456789") == 6 && text_is(paired, KEYBOARD "/state", "pairing"));
    WAIT_TEXT(KEYBOARD "/state", "failed");
    CHECK(text_is(paired, KEYBOARD "/error", "a wrong number, or it went away"));
    pair_with(KEYBOARD);
    WAIT_TEXT(KEYBOARD "/state", "connected");
    CHECK(is_missing(paired, KEYBOARD "/number") && is_missing(paired, KEYBOARD "/error"));

    /* These two are close, and need none. The speaker never pairs. */
    pair_with(MOUSE);
    WAIT_TEXT(MOUSE "/state", "connected");
    pair_with(SPEAKER);
    WAIT_TEXT(SPEAKER "/state", "failed");
    pair_with(SIMPLE);
    WAIT_TEXT(SIMPLE "/state", "connected");

    /* A change of the list disconnects nobody else, and one given up never connects. */
    CHECK(forget(SPEAKER) == OK && forget(SIMPLE) == OK);
    pair_with(SIMPLE);
    CHECK(forget(SIMPLE) == OK && is_missing(paired, SIMPLE));
    thread_sleep(MORE_THAN_A_CONNECT_MS);
    CHECK(text_is(paired, KEYBOARD "/state", "connected") && text_is(paired, MOUSE "/state", "connected"));
    CHECK(is_missing(paired, SIMPLE) && db_close(nearby) == OK);
    WAIT_SOON(saved(2));
    CHECK(saved(2));
}

/* They connect by themselves, without a search. */
static void test_back(void)
{
    WAIT_TEXT(KEYBOARD "/state", "connected");
    WAIT_TEXT(MOUSE "/state", "connected");
    CHECK(text_is(paired, KEYBOARD "/name", "Test keyboard") && is_missing(paired, SPEAKER));
    CHECK(forget(KEYBOARD) == OK);
    WAIT_SOON(saved(1));
    CHECK(saved(1));
}

static void test_forgotten(void)
{
    WAIT_TEXT(MOUSE "/state", "connected");
    thread_sleep(MORE_THAN_A_CONNECT_MS);
    CHECK(is_missing(paired, KEYBOARD) && forget(MOUSE) == OK);
}

/* Where this is in the log, after `from`, or NULL. */
static const char *find_next(const char *from, const char *text)
{
    const char *at = from ? strstr(from, text) : NULL;

    if (!at)
        test_print(text);
    return at;
}

/* The strongest one is paired by itself, without a number. */
static void test_no_keyboard(void)
{
    static char all[65537];
    Database *first;

    CHECK(!device_exists("keyboard"));
    WAIT_SOON(db_open("/dev/bluetooth/first_keyboard", OPEN_READ, &first, NULL, 0) == OK);
    CHECK(text_is(first, "state", "wait"));
    WAIT_SOON(text_is(first, "state", "search"));
    WAIT_SOON(text_is(first, "state", "done"));
    CHECK(text_is(first, "state", "done") && db_close(first) == OK && device_exists("keyboard"));
    CHECK(text_is(paired, SIMPLE "/state", "connected") && is_missing(paired, KEYBOARD));

    all[log_read(all, sizeof all - 1)] = '\0';
    const char *at = find_next(all, "bluetooth: No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close");
    at = find_next(at, "bluetooth: " SIMPLE " paired: \"Test simple keyboard\"");
    CHECK(find_next(at, "bluetooth: Keyboard connected.\n"));
    CHECK(forget(SIMPLE) == OK);
}

void kernel_main(void)
{
    const char *phase = getenv(PHASE);
    int number = phase ? atoi(phase) : 1;
    char next[2] = { (char)('0' + number + 1), '\0' };

    if (number == 4)
        input_leave_out_keyboard();
    log_start();
    kernel_start(drivers);
    open_paired();
    if (number == 1)
        test_pairing();
    else if (number == 2)
        test_back();
    else if (number == 3)
        test_forgotten();
    else
        test_no_keyboard();
    db_close(paired);
    drivers_stop();
    if (test_failures > 0 || number == 4)
        test_end();
    setenv(PHASE, next, 1);
    log_drain();
    platform_restart(false);
}

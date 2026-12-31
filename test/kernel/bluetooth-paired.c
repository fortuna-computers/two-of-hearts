/* /dev/bluetooth: what is paired, kept in the NVRAM, and the settings, with a fake radio and a fake NVRAM. The
 * argument says what the NVRAM has at the start: nothing, or one of the names in kernel_main. */
#include "settings-tests.h"

#include "bluetooth-keyboard.h"
#include "build/tests.h"
#include "devices/bluetooth.h"
#include "devices/nvram.h"
#include "module.h"
#include "part.h"

#define PAIRED "/dev/bluetooth/paired"
#define SETTINGS "/dev/bluetooth/settings"
#define USER "/sd/settings/system"
#define STORED "bt-paired"
#define FIRST "C4:12:F5:0A:33:01"
#define SECOND "C4:12:F5:0A:33:02"
#define ROUNDS 1000

/* ---- The radio ---- */

static Lock radio_lock; /* covers all of it */
static struct {
    bool on, was_on;
    unsigned count;                  /* of the last list */
    BluetoothPairing list[8];
    unsigned lists, switches, order_errors; /* order: on before a list */
    int unanswered;                  /* so many calls get no answer */
    Error refuse_list;
} radio;

static Error answer(void)
{
    if (radio.unanswered == 0)
        return OK;
    radio.unanswered--;
    return ERROR_NO_ANSWER;
}

static Error set_on(Device *d, bool on)
{
    (void)d;
    lock(&radio_lock);
    Error e = answer();
    if (e == OK) {
        radio.order_errors += on && radio.lists == 0;
        radio.on = on;
        radio.was_on |= on;
        radio.switches++;
    }
    unlock(&radio_lock);
    return e;
}

static Error set_paired(Device *d, const BluetoothPairing *list, unsigned count)
{
    (void)d;
    lock(&radio_lock);
    Error e = answer();
    if (e == OK) {
        radio.lists++;
        e = radio.refuse_list;
        CHECK(count <= 8);
        radio.count = count;
        memcpy(radio.list, list, count * sizeof *list);
    }
    unlock(&radio_lock);
    return e;
}

static Error start_radio(void);
static void stop_radio(void)
{
    lock(&radio_lock);
    radio.on = false;
    radio.count = radio.lists = 0;
    unlock(&radio_lock);
}

static BluetoothDriver radio_driver = {
    .common = { .part = { .name = "radio" }, .type = "bluetooth", .start = start_radio, .stop = stop_radio },
    .set_on = set_on,
    .set_paired = set_paired,
};
static Device *radio_device;

static Error start_radio(void)
{
    radio_device = device_add(&radio_driver.common, "a radio", NULL);
    return radio_device ? OK : ERROR_NO_MEMORY;
}

static bool radio_is(bool on, unsigned count)
{
    lock(&radio_lock);
    bool is = radio.on == on && radio.count == count && radio.lists > 0;
    unlock(&radio_lock);
    return is;
}

/* ---- The NVRAM ---- */

static Lock nvram_lock; /* covers all of it */
static struct {
    uint8_t *value;
    size_t size; /* 0: none */
    unsigned writes;
    Error read_error, write_error;
} nvram;

static Error get_value_of(Device *d, const char *name, void *to, size_t size, size_t *got)
{
    Error e = OK;

    (void)d;
    if (strcmp(name, STORED) != 0)
        return ERROR_NVRAM_NO_VALUE;
    lock(&nvram_lock);
    if (nvram.read_error != OK) {
        e = nvram.read_error;
    } else if (nvram.size == 0) {
        e = ERROR_NVRAM_NO_VALUE;
    } else {
        *got = nvram.size;
        if (nvram.size > size)
            e = ERROR_BAD_REQUEST;
        else
            memcpy(to, nvram.value, nvram.size);
    }
    unlock(&nvram_lock);
    return e;
}

static Error set_value_of(Device *d, const char *name, const void *from, size_t size)
{
    (void)d;
    if (strcmp(name, STORED) != 0)
        return OK;
    CHECK(size >= 1 && size <= NVRAM_VALUE_MAX);
    lock(&nvram_lock);
    Error e = nvram.write_error;
    nvram.writes++;
    if (e == OK) {
        memcpy(nvram.value, from, size);
        nvram.size = size;
    }
    unlock(&nvram_lock);
    return e;
}

static Error start_nvram(void);
static void stop_nothing(void) {}

static NvramDriver nvram_fake = {
    .common = { .part = { .name = "values" }, .type = "nvram", .start = start_nvram, .stop = stop_nothing },
    .get = get_value_of,
    .set = set_value_of,
};

static Error start_nvram(void)
{
    return device_add(&nvram_fake.common, "values", NULL) ? OK : ERROR_NO_MEMORY;
}

static unsigned writes(void)
{
    lock(&nvram_lock);
    unsigned count = nvram.writes;
    unlock(&nvram_lock);
    return count;
}

static void fail_nvram(Error read_error, Error write_error)
{
    lock(&nvram_lock);
    nvram.read_error = read_error;
    nvram.write_error = write_error;
    unlock(&nvram_lock);
}

/* ---- What the NVRAM has. Written here byte by byte, so that a change of the format is noticed ---- */

/* The key's address ends with `number`; the peer's own begins with C5 if it differs. */
static size_t put_entry(uint8_t *to, unsigned number, bool differs, const char *name, BluetoothKind kind,
                        unsigned keys_size)
{
    const uint8_t address[] = { 0xc4, 0x12, 0xf5, 0x0a, 0x33, (uint8_t)number, 1 };

    memset(to, 0, 65);
    memcpy(to, address, 7);
    memcpy(to + 7, address, 7);
    to[7] += differs;
    strcpy((char *)to + 14, name);
    to[62] = (uint8_t)kind;
    to[63] = (uint8_t)keys_size;
    to[64] = (uint8_t)(keys_size >> 8);
    for (unsigned i = 0; i < keys_size; i++)
        to[65 + i] = (uint8_t)(i * 3 + number);
    return 65 + keys_size;
}

static size_t put_two(uint8_t *to)
{
    size_t size = 2;

    to[0] = 1;
    to[1] = 2;
    size += put_entry(to + size, 1, true, "RK302", BLUETOOTH_KEYBOARD, 256);
    return size + put_entry(to + size, 2, false, "", BLUETOOTH_MOUSE, 5);
}

static size_t put_many(uint8_t *to, unsigned count)
{
    size_t size = 2;

    to[0] = 1;
    to[1] = (uint8_t)count;
    for (unsigned i = 0; i < count; i++)
        size += put_entry(to + size, i + 1, false, "one of many", BLUETOOTH_OTHER, 256);
    return size;
}

static bool nvram_has(const uint8_t *expected, size_t size)
{
    lock(&nvram_lock);
    bool has_it = nvram.size == size && memcmp(nvram.value, expected, size) == 0;
    unlock(&nvram_lock);
    return has_it;
}

/* ---- Help ---- */

static Database *paired, *settings;

/* An item of the part's list, or how many there are if name is NULL. */
static bool part_is(const char *name, const char *expected)
{
    PartValue value;
    ValueData data;
    char text[VALUE_TEXT_SIZE];

    CHECK(part_value_find(part_find("bluetooth"), name, &value) && part_value_read(&value, &data) == OK);
    value_to_text(value.row, &data, text, sizeof text);
    return strcmp(text, expected) == 0;
}

static Error set_part(const char *name, const char *text)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("bluetooth"), name, &value));
    CHECK(value_from_text(value.row, text, &data) == OK);
    return part_value_change(&value, &data);
}

static bool part_has(unsigned number, const char *name, const char *address, const char *kind, bool connected)
{
    PartValue value;
    ValueData data[4];

    CHECK(part_value_find(part_find("bluetooth"), "paired", &value));
    if (part_value_item(&value, number, data, 4) != ITEM_OK)
        return false;
    return strcmp(data[0].text, name) == 0 && strcmp(data[1].text, address) == 0 &&
           strcmp(value.row->item[2].names[data[2].number], kind) == 0 &&
           strcmp(value.row->item[3].names[data[3].number], connected ? "connected" : "away") == 0;
}

static unsigned part_count(void)
{
    PartValue value;
    ValueData data[4];
    unsigned count = 0;

    CHECK(part_value_find(part_find("bluetooth"), "paired", &value));
    while (part_value_item(&value, count, data, 4) == ITEM_OK)
        count++;
    return count;
}

static Error change(Database *db, DbChange change)
{
    Error e = db_change(db, &change);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static Error forget(const char *key)
{
    return change(paired, (DbChange){ .action = DB_REMOVE, .key = key });
}

static Error set_bool(const char *key, bool value)
{
    return change(settings, (DbChange){ .action = DB_SET, .key = key,
                                        .value = { .type = DB_BOOL, .boolean = value } });
}

static bool bool_is(const char *key, bool expected)
{
    bool value = !expected;

    return db_get_bool(settings, key, &value) == OK && value == expected;
}

static bool saved(const char *key, bool expected)
{
    Database *file;
    bool value = !expected;

    if (db_open(USER, OPEN_READ, &file, NULL, 0) != OK)
        return false;
    db_get_bool(file, key, &value);
    db_abandon(file);
    return value == expected;
}

static Stream *subscribe(Database *db, const char *key)
{
    Stream *changes = NULL;

    CHECK(db_subscribe(db, key, &changes) == OK);
    return changes;
}

static bool heard_of(Stream *changes)
{
    size_t got;

    return stream_read(changes, NULL, 0, &got, 0) == OK;
}

static void connect(unsigned number, bool differs, bool connected)
{
    BluetoothAddress a = { { 0xc4, 0x12, 0xf5, 0x0a, 0x33, (uint8_t)number }, true };

    a.bytes[0] += differs;
    bluetooth_connected_event(radio_device, &a, connected);
}

static bool is_there(void)
{
    Database *db = NULL;
    Error e = db_open(PAIRED, OPEN_READ, &db, NULL, 0);

    if (db)
        db_abandon(db);
    CHECK(e == OK || e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE);
    return e == OK;
}

static void open_both(void)
{
    WAIT_SOON(is_there());
    paired = open_db(PAIRED, OPEN_WRITE);
    settings = open_db(SETTINGS, OPEN_WRITE);
}

static void close_both(void)
{
    db_abandon(paired);
    db_abandon(settings);
}

/* Calls and events of other threads that were on their way have ended. */
static void check_no_writes(unsigned before)
{
    thread_sleep(50);
    CHECK(writes() == before);
}

/* ---- The tests ---- */

static void test_empty(void)
{
    WAIT_SOON(radio_is(true, 0));
    CHECK(radio_is(true, 0) && part_is("radio", "on") && part_count() == 0);
    CHECK(file_is(PAIRED, "") && file_is(SETTINGS, "on = true\npair_without_number = false\n"));
    CHECK(type_error(paired, FIRST) == ERROR_NOT_FOUND && forget(FIRST) == ERROR_NOT_FOUND);
    check_no_writes(0);
    CHECK(logged("bluetooth: ERROR") == 0);
}

static void test_folder(void)
{
    Database *folder = open_db("/dev/bluetooth", OPEN_READ), *none;

    CHECK(type_is(folder, "paired", DB_OBJECT) && text_is(folder, "paired/type", "database"));
    CHECK(text_is(folder, "settings/type", "database") && type_error(folder, "pair") == ERROR_NOT_FOUND &&
          text_is(folder, "nearby/type", "database"));
    CHECK(db_close(folder) == OK);
    CHECK(db_open("/dev/bluetooth/none", OPEN_READ, &none, NULL, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(db_open(PAIRED "/x", OPEN_READ, &none, NULL, 0) == ERROR_FILE_NOT_FOLDER);
    CHECK(db_open(PAIRED, OPEN_WRITE | OPEN_NEW, &none, NULL, 0) == ERROR_FILE_EXISTS);
}

static void test_reading(void)
{
    WAIT_SOON(radio_is(true, 2));
    lock(&radio_lock);
    const BluetoothPairing *p = &radio.list[0];
    CHECK(radio.count == 2 && radio.lists == 1 && radio.order_errors == 0);
    CHECK(p->peer.address.bytes[0] == 0xc5 && p->peer.address.random && strcmp(p->peer.name, "RK302") == 0);
    CHECK(p->peer.kind == BLUETOOTH_KEYBOARD && p->keys_size == 256 && p->keys[255] == (uint8_t)(255 * 3 + 1));
    CHECK(p[1].peer.address.bytes[5] == 2 && p[1].keys_size == 5 && p[1].keys[4] == 14);
    unlock(&radio_lock);

    CHECK(file_is(PAIRED, "[\"" FIRST "\"]\nname = \"RK302\"\nkind = \"keyboard\"\nstate = \"away\"\n\n"
                          "[\"" SECOND "\"]\nname = \"\"\nkind = \"mouse\"\nstate = \"away\"\n"));
    CHECK(type_is(paired, FIRST, DB_OBJECT) && text_is(paired, "c4:12:f5:0a:33:01/name", "RK302"));
    CHECK(type_error(paired, FIRST "/none") == ERROR_NOT_FOUND);
    CHECK(type_error(paired, FIRST "0") == ERROR_NOT_FOUND);
    CHECK(type_error(paired, "C4:12:F5:0A:33:0") == ERROR_NOT_FOUND);
    CHECK(part_count() == 2 && part_has(0, "RK302", FIRST, "keyboard", false));
    CHECK(part_has(1, "", SECOND, "mouse", false));
    check_no_writes(0);
}

static void test_connected(void)
{
    Stream *first = subscribe(paired, FIRST), *second = subscribe(paired, SECOND "/state");

    connect(1, true, true); /* its permanent address, not the key */
    CHECK(text_is(paired, FIRST "/state", "connected") && heard_of(first) && !heard_of(second));
    CHECK(part_has(0, "RK302", FIRST, "keyboard", true));
    connect(1, true, true);
    connect(1, false, false);
    connect(7, false, true);
    CHECK(!heard_of(first) && text_is(paired, FIRST "/state", "connected"));
    connect(2, false, true);
    CHECK(heard_of(second) && text_is(paired, SECOND "/state", "connected"));
    connect(2, false, false);
    CHECK(heard_of(second) && text_is(paired, SECOND "/state", "away") && !heard_of(first));
    CHECK(stream_close(first) == OK && stream_close(second) == OK);
    check_no_writes(0);
}

static void test_refused(void)
{
    CHECK(forget("C4:12:F5:0A:33:09") == ERROR_NOT_FOUND && forget(FIRST "/none") == ERROR_NOT_FOUND);
    CHECK(forget(FIRST "/name") == ERROR_NOT_SUPPORTED);
    CHECK(change(paired, (DbChange){ .action = DB_SET, .key = FIRST "/name",
                                     .value = { .type = DB_TEXT, .text = "x" } }) == ERROR_NOT_SUPPORTED);
    CHECK(change(paired, (DbChange){ .action = DB_SET, .key = "C4:12:F5:0A:33:09",
                                     .value = { .type = DB_OBJECT } }) == ERROR_NOT_FOUND);
    /* All or nothing. */
    CHECK(db_remove(paired, FIRST) == OK);
    CHECK(db_change(paired, &(DbChange){ .action = DB_SET, .key = SECOND "/name",
                                         .value = { .type = DB_TEXT, .text = "x" } }) == OK);
    CHECK(db_flush(paired) == ERROR_NOT_SUPPORTED);
    db_undo(paired);
    CHECK(part_count() == 2);
    check_no_writes(0);
}

/* The list and the radio come again, and the path stays. */
static void test_restart(void)
{
    Stream *changes = subscribe(paired, FIRST);

    CHECK(text_is(paired, FIRST "/state", "connected"));
    CHECK(driver_restart(&radio_driver.common) == OK);
    CHECK(text_is(paired, FIRST "/state", "away") && heard_of(changes));
    WAIT_SOON(radio_is(true, 2));
    CHECK(radio_is(true, 2) && stream_close(changes) == OK);

    /* The driver stops answering in the middle: a restart, and all of it again. */
    PartCounts before, after;
    part_counts(&radio_driver.common.part, &before);
    lock(&radio_lock);
    radio.unanswered = 1;
    unlock(&radio_lock);
    CHECK(set_bool("on", false) == OK && set_bool("on", true) == OK && set_bool("on", false) == OK);
    WAIT_SOON((part_counts(&radio_driver.common.part, &after), after.restarts > before.restarts) &&
              radio_is(false, 2));
    CHECK(after.restarts == before.restarts + 1 && radio_is(false, 2));
    CHECK(set_bool("on", true) == OK);
    WAIT_SOON(radio_is(true, 2));
    lock(&radio_lock);
    CHECK(radio.order_errors == 0);
    unlock(&radio_lock);
    CHECK(radio_is(true, 2) && part_count() == 2);
    check_no_writes(0);
}

static void test_forgetting(void)
{
    static uint8_t expected[400];
    size_t size = 2 + put_entry(expected + 2, 2, false, "", BLUETOOTH_MOUSE, 5);

    expected[0] = expected[1] = 1;
    connect(1, true, true);
    CHECK(forget("c4:12:f5:0a:33:01") == OK && type_error(paired, FIRST) == ERROR_NOT_FOUND);
    WAIT_SOON(radio_is(true, 1) && nvram_has(expected, size));
    CHECK(radio_is(true, 1) && nvram_has(expected, size) && writes() == 1);
    connect(1, true, false); /* the driver disconnects it */
    CHECK(part_count() == 1 && part_has(0, "", SECOND, "mouse", false));
    CHECK(forget(SECOND) == OK);
    WAIT_SOON(radio_is(true, 0) && nvram_has((const uint8_t[]){ 1, 0 }, 2));
    CHECK(radio_is(true, 0) && nvram_has((const uint8_t[]){ 1, 0 }, 2) && writes() == 2);
    CHECK(file_is(PAIRED, ""));
}

/* With 8 paired: the largest value, two forgotten at once, and an NVRAM that fails. */
static void test_many(void)
{
    static uint8_t expected[2 + 8 * 321];

    WAIT_SOON(radio_is(true, 8));
    CHECK(radio_is(true, 8) && part_count() == 8);

    fail_nvram(OK, ERROR_NVRAM_FULL);
    CHECK(forget("C4:12:F5:0A:33:08") == OK);
    WAIT_SOON(logged("bluetooth: ERROR: the list of what is paired is not saved: ") == 1);
    CHECK(logged("bluetooth: ERROR: the list of what is paired is not saved: ") == 1);
    CHECK(part_count() == 7 && writes() == 1 && nvram_has(expected, put_many(expected, 8)));

    /* One that can't be read isn't written over. */
    fail_nvram(ERROR_NVRAM_FULL, OK);
    CHECK(forget("C4:12:F5:0A:33:07") == OK);
    WAIT_SOON(logged("bluetooth: ERROR: the list of what is paired is not saved: ") == 2);
    CHECK(part_count() == 6 && writes() == 1);

    fail_nvram(OK, OK);
    CHECK(db_remove(paired, "C4:12:F5:0A:33:05") == OK && db_remove(paired, "C4:12:F5:0A:33:06") == OK);
    CHECK(db_flush(paired) == OK);
    size_t size = put_many(expected, 4);
    WAIT_SOON(radio_is(true, 4) && nvram_has(expected, size));
    CHECK(radio_is(true, 4) && nvram_has(expected, size) && writes() == 2 && part_count() == 4);
}

static void test_damaged(void)
{
    CHECK(part_count() == 0 && file_is(PAIRED, ""));
    CHECK(logged("bluetooth: ERROR: the list of what is paired is damaged, and ignored\n") == 1);
    WAIT_SOON(radio_is(true, 0));
    CHECK(radio_is(true, 0));
    check_no_writes(0);
}

static void test_unreadable(void)
{
    CHECK(part_count() == 0 && file_is(PAIRED, ""));
    CHECK(logged("bluetooth: ERROR: the list of what is paired can't be read: ") == 1);
    WAIT_SOON(radio_is(true, 0));
    CHECK(radio_is(true, 0) && forget(FIRST) == ERROR_NOT_FOUND);
    check_no_writes(0);
}

static void test_settings(void)
{
    CHECK(set_bool("none", true) == ERROR_NOT_FOUND && set_and_flush(settings, "on", 0) == ERROR_BAD_REQUEST);
    CHECK(change(settings, (DbChange){ .action = DB_REMOVE, .key = "on" }) == ERROR_NOT_SUPPORTED);
    CHECK(db_set_bool(settings, "on", false) == OK && db_set_int(settings, "pair_without_number", 1) == OK);
    CHECK(db_flush(settings) == ERROR_BAD_REQUEST);
    db_undo(settings);
    CHECK(bool_is("on", true) && bool_is("pair_without_number", false) && type_error(settings, "x") == ERROR_NOT_FOUND);
    CHECK(radio_is(true, 0));

    CHECK(set_bool("on", false) == OK && bool_is("on", false) && set_bool("pair_without_number", true) == OK);
    WAIT_SOON(radio_is(false, 0) && part_is("radio", "off"));
    CHECK(radio_is(false, 0) && part_is("radio", "off") && part_is("on", "no") && part_is("pair_without_number", "yes"));
    WAIT_SOON(saved("bluetooth/on", false) && saved("bluetooth/pair_without_number", true));
    CHECK(saved("bluetooth/on", false) && saved("bluetooth/pair_without_number", true));

    Stream *changes = subscribe(settings, "on");
    CHECK(set_part("on", "yes") == OK && heard_of(changes) && bool_is("on", true));
    CHECK(set_part("pair_without_number", "no") == OK && !heard_of(changes) && stream_close(changes) == OK);
    CHECK(bool_is("pair_without_number", false));
    WAIT_SOON(radio_is(true, 0) && saved("bluetooth/on", true) && saved("bluetooth/pair_without_number", false));
    CHECK(radio_is(true, 0) && saved("bluetooth/on", true) && saved("bluetooth/pair_without_number", false));
}

static void test_off(void)
{
    WAIT_SOON(part_is("radio", "off") && radio_is(false, 2));
    thread_sleep(50);
    lock(&radio_lock);
    CHECK(!radio.was_on && radio.switches == 0 && radio.count == 2);
    unlock(&radio_lock);
    CHECK(bool_is("on", false) && bool_is("pair_without_number", true));
    CHECK(set_bool("on", true) == OK);
    WAIT_SOON(radio_is(true, 2));
    CHECK(radio_is(true, 2));
}

/* A driver that doesn't take the list still turns the radio on. */
static void test_refused_list(void)
{
    lock(&radio_lock);
    radio.refuse_list = ERROR_NOT_SUPPORTED;
    unlock(&radio_lock);
    CHECK(driver_restart(&radio_driver.common) == OK);
    WAIT_SOON(radio_is(true, 2));
    CHECK(radio_is(true, 2));
    CHECK(logged("bluetooth: ERROR: a radio doesn't take the list of what is paired: ") == 1);
}

static void test_gone(void)
{
    bool value;
    Device *second = device_add(&radio_driver.common, "another", NULL);

    CHECK(second && logged("bluetooth: another: ignored, there is another one already\n") == 1);
    device_remove(second);
    CHECK(is_there());

    device_remove(radio_device);
    WAIT_SOON(!is_there());
    CHECK(!is_there() && part_is("radio", "none") && part_count() == 2);
    CHECK(type_error(paired, FIRST) == ERROR_GONE && forget(FIRST) == ERROR_GONE);
    CHECK(db_get_bool(settings, "on", &value) == ERROR_GONE);
    close_both();

    CHECK(start_radio() == OK);
    open_both();
    WAIT_SOON(radio_is(true, 2));
    CHECK(radio_is(true, 2) && text_is(paired, FIRST "/name", "RK302"));
}

/* ---- Several threads ---- */

static atomic_int running, bad;

static void send_events(void *arg)
{
    (void)arg;
    for (int i = 0; i < ROUNDS; i++)
        connect(1 + i / 2 % 2, i / 2 % 2 == 0, i % 2 == 0);
    atomic_fetch_sub(&running, 1);
}

static void read_often(void *arg)
{
    char text[20];

    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        Error e = db_get_text(paired, FIRST "/state", text, sizeof text, NULL);

        if (e != OK || (strcmp(text, "away") != 0 && strcmp(text, "connected") != 0) || part_count() != 2)
            atomic_fetch_add(&bad, 1);
    }
    atomic_fetch_sub(&running, 1);
}

static void switch_often(void *arg)
{
    (void)arg;
    for (int i = 0; i < ROUNDS; i++)
        if (set_bool("on", i % 2) != OK)
            atomic_fetch_add(&bad, 1);
    atomic_fetch_sub(&running, 1);
}

static void test_threads(void)
{
    atomic_store(&running, 3);
    CHECK(thread_create("events", send_events, NULL, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("reader", read_often, NULL, 8192, PRIORITY_NORMAL));
    CHECK(thread_create("switcher", switch_often, NULL, 8192, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&running) == 0);
    CHECK(atomic_load(&running) == 0 && atomic_load(&bad) == 0);
    WAIT_SOON(radio_is(true, 2) && part_is("radio", "on")); /* the last change was to on */
    CHECK(radio_is(true, 2) && part_is("radio", "on") && text_is(paired, FIRST "/state", "away"));
}

/* ---- The start ---- */

static bool argument_is(const char *name)
{
    return strcmp(test_argument, name) == 0;
}

/* False: the computer has no NVRAM. */
static bool fill_nvram(void)
{
    nvram.value = mem_alloc(NVRAM_VALUE_MAX);
    CHECK(nvram.value != NULL);
    if (argument_is("two") || argument_is("off"))
        nvram.size = put_two(nvram.value);
    if (argument_is("many"))
        nvram.size = put_many(nvram.value, 8);
    if (argument_is("format")) {
        nvram.size = put_two(nvram.value);
        nvram.value[0] = 2;
    }
    if (argument_is("cut"))
        nvram.size = put_two(nvram.value) - 1;
    if (argument_is("longer"))
        nvram.size = put_two(nvram.value) + 1;
    if (argument_is("nine"))
        nvram.size = put_many(nvram.value, 9);
    if (argument_is("twice")) {
        nvram.size = put_two(nvram.value);
        nvram.value[2 + 65 + 256 + 5] = 1; /* the second gets the address of the first */
    }
    if (argument_is("unreadable")) {
        nvram.size = put_two(nvram.value);
        nvram.read_error = ERROR_NVRAM_FULL; /* any but those that restart the driver */
    }
    return !argument_is("none");
}

void kernel_main(void)
{
    static Driver *all[5] = { &driver.common, &radio_driver.common, &fake_keyboard_driver.common };
    bool damaged = argument_is("format") || argument_is("cut") || argument_is("longer") || argument_is("nine") ||
                   argument_is("twice");

    lock_init(&radio_lock);
    lock_init(&nvram_lock);
    if (fill_nvram())
        all[3] = &nvram_fake.common;
    has_keyboard = true; /* or else the start without one would search */
    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = true;
    resolver_init();
    modules_init();
    drivers_start(all);
    fs_start();
    create("/sd", "settings", NULL);
    if (argument_is("off"))
        put_file(USER, "[bluetooth]\non = false\npair_without_number = true\n");
    CHECK(!is_there() && part_is("radio", "off")); /* it waits for the settings */
    settings_start();
    open_both();

    if (damaged) {
        test_damaged();
    } else if (argument_is("unreadable") || argument_is("none")) {
        test_unreadable();
    } else if (argument_is("many")) {
        test_many();
    } else if (argument_is("off")) {
        test_off();
        test_refused_list();
    } else if (argument_is("two")) {
        test_reading();
        test_connected();
        test_refused();
        test_restart();
        test_gone();
        test_threads();
        test_forgetting();
    } else {
        test_empty();
        test_folder();
        test_settings();
    }
    close_both();
    drivers_stop();
    test_end();
}

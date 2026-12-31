/* What the Nano makes of connected Bluetooth peers (bt-hid.c), and its driver bt_keyboard, with invented peers in
 * the place of NimBLE and of the driver bt. The test's thread is bt's, NimBLE's and the module's. */
#include "bt.h"

#include "log.h"
#include "test.h"

#define NEVER_MS 100 /* long enough for what must not come */
#define DEVICES 4
#define SHIFT 0xE1

/* ---- The invented peers ---- */

/* As the RK302's: the keys are report 1, with lights, and the media keys report 2. */
static const uint8_t keyboard_description[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x05, 0x75, 0x01, 0x05, 0x08,
    0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01, 0x75, 0x03, 0x91, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00,
    0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0, 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85,
    0x02, 0x19, 0x00, 0x2A, 0x3C, 0x02, 0x15, 0x00, 0x26, 0x3C, 0x02, 0x95, 0x01, 0x75, 0x10, 0x81, 0x00, 0xC0,
};
static const uint8_t mouse_description[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x03, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
    0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01, 0x05, 0x01,
    0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06, 0xC0, 0xC0,
};

/* Each has the same attributes: the description at 10, then reports at 20, 30..., with their number and type 1
 * after them, and what turns them on 2 after. */
enum { KEYS = 20, MEDIA = 30, LIGHTS = 40, MOVES = 50, CHARACTERISTICS = 5 };
static const BtCharacteristic characteristics[CHARACTERISTICS] = {
    { .kind = 0x2A4B, .value = 10, .last = 19 },     { .kind = 0x2A4D, .value = KEYS, .last = 29 },
    { .kind = 0x2A4D, .value = MEDIA, .last = 39 },  { .kind = 0x2A4D, .value = LIGHTS, .last = 49 },
    { .kind = 0x2A4D, .value = MOVES, .last = 59 },
};

typedef struct {
    bool connected;
    bool no_service, no_lights, lights_answered, refuses, refuses_lights;
    const uint8_t *description;
    size_t description_length;
    bool on[CHARACTERISTICS]; /* the reports that were turned on */
    int lights;               /* -1: never set */
} Peer;

#define LINKS 8
static Lock radio_lock; /* covers these */
static Peer radio[LINKS];
static bool holds;          /* the requests to `held_link` wait */
static BtLink held_link;
static Thread *asker;
static int waiting;         /* requests that wait now */
static int requests, mistakes;
static int read_good, read_bad;

/* With radio_lock, which it may release meanwhile. */
static BtAnswer answer(BtLink link)
{
    requests++;
    while (holds && link == held_link && radio[link].connected) {
        asker = thread_self();
        waiting = 1;
        unlock(&radio_lock);
        thread_sleep(FOREVER);
        lock(&radio_lock);
    }
    waiting = 0;
    if (!radio[link].connected)
        return BT_GONE;
    return radio[link].refuses ? BT_REFUSED : BT_ANSWERED;
}

BtAnswer bt_gatt_ask_long_messages(BtLink link)
{
    lock(&radio_lock);
    BtAnswer a = answer(link);
    unlock(&radio_lock);
    return a;
}

BtAnswer bt_gatt_list(BtLink link, uint16_t service, BtCharacteristic *list, unsigned max, unsigned *count)
{
    lock(&radio_lock);
    BtAnswer a = answer(link);
    CHECK(service == 0x1812 && max >= CHARACTERISTICS);
    *count = 0;
    for (int i = 0; a == BT_ANSWERED && !radio[link].no_service && i < CHARACTERISTICS; i++) {
        if (characteristics[i].value == LIGHTS && radio[link].no_lights)
            continue;
        list[*count] = characteristics[i];
        list[(*count)++].properties = radio[link].lights_answered ? BT_WRITE_ANSWERED : 4;
    }
    unlock(&radio_lock);
    return a;
}

BtAnswer bt_gatt_find_descriptors(BtLink link, BtCharacteristic *c)
{
    lock(&radio_lock);
    BtAnswer a = answer(link);
    c->reference = c->value + 1;
    c->notification_switch = c->value == LIGHTS ? 0 : c->value + 2;
    unlock(&radio_lock);
    return a;
}

BtAnswer bt_gatt_read(BtLink link, uint16_t attribute, void *buffer, size_t size, size_t *length)
{
    static const uint8_t references[][2] = { { 1, 1 }, { 2, 1 }, { 1, 2 }, { 3, 1 } };

    lock(&radio_lock);
    BtAnswer a = answer(link);
    const void *from = radio[link].description;
    *length = radio[link].description_length;
    if (attribute != 10) {
        from = references[(attribute - KEYS) / 10];
        *length = 2;
    }
    CHECK(*length <= size);
    memcpy(buffer, from, *length);
    unlock(&radio_lock);
    return a;
}

BtAnswer bt_gatt_write(BtLink link, uint16_t attribute, const void *data, size_t length, bool answered)
{
    lock(&radio_lock);
    BtAnswer a = answer(link);
    Peer *p = &radio[link];
    if (a == BT_ANSWERED && attribute == LIGHTS) {
        mistakes += length != 1 || answered != p->lights_answered;
        p->lights = *(const uint8_t *)data;
        a = p->refuses_lights ? BT_REFUSED : BT_ANSWERED;
    } else if (a == BT_ANSWERED) {
        mistakes += length != 2 || !answered || memcmp(data, "\1", 2) != 0;
        p->on[attribute / 10 - 1] = true;
    }
    unlock(&radio_lock);
    return a;
}

void bt_gatt_end(BtLink link)
{
    lock(&radio_lock);
    if (waiting && link == held_link)
        thread_wake(asker);
    unlock(&radio_lock);
}

/* The requests to this one wait, or go on. */
static void hold(BtLink link, bool on)
{
    lock(&radio_lock);
    holds = on;
    held_link = link;
    if (waiting)
        thread_wake(asker);
    unlock(&radio_lock);
}

static bool is_waiting(void)
{
    lock(&radio_lock);
    bool is = waiting;
    unlock(&radio_lock);
    return is;
}

static Peer look(BtLink link)
{
    lock(&radio_lock);
    Peer p = radio[link];
    unlock(&radio_lock);
    return p;
}

/* ---- The place of the driver bt ---- */

Lock bt_lock;

void bt_wake(void) {}

void bt_paired_was_read(BtLink link, bool good)
{
    (void)link;
    lock(&radio_lock);
    read_good += good;
    read_bad += !good;
    unlock(&radio_lock);
}

static int reads(bool good)
{
    lock(&radio_lock);
    int count = good ? read_good : read_bad;
    unlock(&radio_lock);
    return count;
}

static void connect(BtLink link, Peer p)
{
    p.connected = true;
    p.lights = -1;
    lock(&radio_lock);
    radio[link] = p;
    unlock(&radio_lock);
    lock(&bt_lock);
    bt_hid_connected(link, link == 7 ? "" : "Invented");
    unlock(&bt_lock);
}

static void disconnect(BtLink link)
{
    lock(&radio_lock);
    radio[link].connected = false;
    unlock(&radio_lock);
    lock(&bt_lock);
    bt_hid_disconnected(link);
    unlock(&bt_lock);
}

static Error start_bt(void)
{
    return bt_hid_start() ? OK : ERROR_NO_MEMORY;
}

/* As when the radio goes off. */
static void stop_bt(void)
{
    for (BtLink i = 0; i < LINKS; i++)
        disconnect(i);
    bt_hid_stop();
}

BluetoothDriver bt_driver = {
    .common = { .part = { .name = "bt" }, .type = "bluetooth", .start = start_bt, .stop = stop_bt },
};

static const Peer keyboard = { .description = keyboard_description,
                               .description_length = sizeof keyboard_description };
static const Peer mouse = { .description = mouse_description, .description_length = sizeof mouse_description };

/* ---- The module ---- */

static Lock module_lock; /* covers these */
static Device *devices[DEVICES];
static int device_count, added, removed;
static char keys[200]; /* what was typed */
static atomic_bool set_when_added;

static void added_event(Device *d)
{
    if (atomic_load(&set_when_added))
        CHECK(keyboard_set_lights(d, LIGHT_NUM_LOCK) == OK);
    lock(&module_lock);
    if (device_count < DEVICES)
        devices[device_count++] = d;
    added++;
    unlock(&module_lock);
}

static void removed_event(Device *d, bool restarting)
{
    int i = 0;

    (void)restarting;
    lock(&module_lock);
    while (i < device_count && devices[i] != d)
        i++;
    CHECK(i < device_count);
    devices[i] = devices[--device_count];
    removed++;
    unlock(&module_lock);
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    (void)d;
    lock(&module_lock);
    size_t used = strlen(keys);
    snprintf(keys + used, sizeof keys - used, "%c%02X ", pressed ? '+' : '-', key);
    unlock(&module_lock);
}

static KeyboardEvents events = {
    .common = { "keyboard", added_event, removed_event },
    .key_event = key_event,
};

static int count_devices(void)
{
    lock(&module_lock);
    int count = device_count;
    unlock(&module_lock);
    return count;
}

/* The only one. */
static Device *device(void)
{
    lock(&module_lock);
    CHECK(device_count == 1);
    Device *d = devices[0];
    unlock(&module_lock);
    return d;
}

/* ---- Helpers ---- */

#define COMES(condition)      \
    do {                      \
        WAIT_SOON(condition); \
        CHECK(condition);     \
    } while (0)

/* A report of the keyboard: the modifiers, then the keys. */
static void type(BtLink link, uint16_t attribute, uint8_t modifiers, uint8_t first, uint8_t second)
{
    const uint8_t report[8] = { modifiers, 0, first, second };

    bt_hid_report(link, attribute, report, sizeof report);
}

static void expect_keys(int line, const char *expected)
{
    lock(&module_lock);
    if (strcmp(keys, expected) != 0) {
        test_print(keys);
        test_check(false, __FILE__, line, expected);
    }
    keys[0] = '\0';
    unlock(&module_lock);
}
#define EXPECT_KEYS(expected) expect_keys(__LINE__, expected)

/* ---- The tests ---- */

static void test_typing(void)
{
    connect(1, keyboard);
    COMES(count_devices() == 1);
    CHECK(strcmp(device()->name, "Invented") == 0);
    Peer p = look(1);
    CHECK(p.on[KEYS / 10 - 1] && !p.on[MEDIA / 10 - 1] && !p.on[MOVES / 10 - 1]);
    CHECK(reads(true) == 1 && reads(false) == 0);

    type(1, KEYS, 0, 4, 0);
    type(1, KEYS, 2, 4, 5);
    type(1, MEDIA, 0, 6, 0); /* another report */
    type(1, 99, 0, 6, 0);
    type(2, KEYS, 0, 6, 0); /* another connection */
    type(1, KEYS, 0, 0, 5);
    type(1, KEYS, 0, 0, 0);
    EXPECT_KEYS("+04 +E1 +05 -E1 -04 -05 ");

    /* It goes with a key held, and its link is another's at once. */
    type(1, KEYS, 0, 7, 0);
    disconnect(1);
    type(1, KEYS, 0, 0, 0);
    connect(1, keyboard);
    COMES(count_devices() == 1 && reads(true) == 2);
    type(1, KEYS, 0, 8, 0);
    EXPECT_KEYS("+07 +08 ");
    disconnect(1);
    COMES(count_devices() == 0);
}

static void test_lights(void)
{
    connect(1, keyboard);
    COMES(count_devices() == 1);
    Device *d = device();
    CHECK(look(1).lights == -1);
    CHECK(keyboard_set_lights(d, LIGHT_CAPS_LOCK) == OK && look(1).lights == LIGHT_CAPS_LOCK);
    CHECK(keyboard_set_lights(d, 0) == OK && look(1).lights == 0);
    CHECK(keyboard_set_lights(d, 8) == ERROR_BAD_REQUEST);

    /* It goes during the request. The device mustn't be freed meanwhile. */
    CHECK(device_begin(d) == OK);
    hold(1, true);
    lock(&radio_lock);
    radio[1].connected = false;
    unlock(&radio_lock);
    CHECK(keyboard_set_lights(d, 1) == ERROR_GONE);
    disconnect(1);
    COMES(count_devices() == 0);
    CHECK(keyboard_set_lights(d, 1) == ERROR_GONE);
    device_end(d);
    hold(1, false);

    /* With an answer; and set by the module as soon as it hears of it. */
    Peer other = keyboard;
    other.lights_answered = true;
    atomic_store(&set_when_added, true);
    connect(1, other);
    COMES(count_devices() == 1);
    CHECK(look(1).lights == LIGHT_NUM_LOCK);
    atomic_store(&set_when_added, false);
    disconnect(1);
    COMES(count_devices() == 0);

    /* It refuses them, and has none. */
    for (int i = 0; i < 2; i++) {
        other.refuses_lights = i == 0;
        other.no_lights = i == 1;
        connect(1, other);
        COMES(count_devices() == 1);
        CHECK(keyboard_set_lights(device(), 1) == ERROR_NOT_SUPPORTED);
        disconnect(1);
        COMES(count_devices() == 0);
    }
}

/* Nothing is lost by one that doesn't answer: the others type, and those that go, go. */
static void test_slow(void)
{
    int before = reads(false);

    connect(1, keyboard);
    COMES(count_devices() == 1);
    hold(2, true);
    connect(2, keyboard);
    COMES(is_waiting());
    type(1, KEYS, 0, 4, 0);
    type(1, KEYS, 0, 0, 0);
    EXPECT_KEYS("+04 -04 ");

    /* The driver restarts meanwhile. */
    CHECK(driver_restart(&bt_keyboard_driver.common) == OK);
    CHECK(count_devices() == 1);
    uint64_t start_us = time_now_us();
    CHECK(keyboard_set_lights(device(), 1) == ERROR_NO_ANSWER);
    uint64_t took_us = time_now_us() - start_us;
    CHECK(took_us >= 5900000 && took_us < 30000000);
    CHECK(look(1).lights == -1);
    hold(2, false);
    COMES(count_devices() == 2);
    disconnect(1);
    disconnect(2);
    COMES(count_devices() == 0);

    /* It goes while it is read. That is no failure. */
    hold(2, true);
    connect(2, keyboard);
    COMES(is_waiting());
    disconnect(2);
    COMES(!is_waiting());
    hold(2, false);
    connect(2, keyboard);
    COMES(count_devices() == 1);
    CHECK(reads(false) == before);
    disconnect(2);
    COMES(count_devices() == 0);
}

static void test_other_peers(void)
{
    int good = reads(true), bad = reads(false);
    Peer p = keyboard;

    connect(3, mouse);
    good++;
    COMES(reads(true) == good);
    COMES(look(3).on[MOVES / 10 - 1]);
    CHECK(!look(3).on[KEYS / 10 - 1]);

    p.no_service = true;
    connect(4, p);
    good++;
    COMES(reads(true) == good);

    p.no_service = false;
    p.refuses = true;
    connect(5, p);
    COMES(reads(false) == bad + 1);

    p.refuses = false;
    p.description_length = 40; /* cut in the middle */
    connect(6, p);
    good++;
    COMES(reads(true) == good);
    thread_sleep(NEVER_MS);
    CHECK(count_devices() == 0);

    connect(7, keyboard); /* without a name */
    COMES(count_devices() == 1);
    CHECK(strcmp(device()->name, "Bluetooth keyboard") == 0);
    for (BtLink i = 3; i < LINKS; i++)
        disconnect(i);
    COMES(count_devices() == 0);
}

static void test_restarts(void)
{
    for (BtLink i = 1; i <= BT_CONNECTED_MAX; i++)
        connect(i, keyboard);
    COMES(count_devices() == BT_CONNECTED_MAX);
    type(1, KEYS, 0, 4, 0);
    int asked = requests;
    CHECK(driver_restart(&bt_keyboard_driver.common) == OK);
    CHECK(count_devices() == BT_CONNECTED_MAX);
    CHECK(requests == asked); /* they stayed connected, and weren't read again */
    type(1, KEYS, 0, 4, 0); /* its state began at zero */
    EXPECT_KEYS("+04 +04 ");

    CHECK(driver_restart(&bt_driver.common) == OK);
    CHECK(count_devices() == 0);
    connect(1, keyboard);
    COMES(count_devices() == 1);

    /* They come and go during restarts. */
    for (int round = 0; round < 50; round++) {
        connect(2, keyboard);
        if (round % 3)
            thread_sleep((uint32_t)round % 3);
        CHECK(driver_restart(&bt_keyboard_driver.common) == OK);
        disconnect(2);
    }
    COMES(count_devices() == 1);
    lock(&module_lock);
    CHECK(added == removed + 1);
    unlock(&module_lock);
}

void kernel_main(void)
{
    static Driver *const list[] = { &bt_driver.common, &bt_keyboard_driver.common, NULL };

    lock_init(&radio_lock);
    lock_init(&bt_lock);
    lock_init(&module_lock);
    bt_hid_init();
    bt_keyboard_init();
    events_register(&events.common);
    drivers_start(list);

    test_typing();
    test_lights();
    test_other_peers();
    test_restarts();
    disconnect(1);
    COMES(count_devices() == 0);
    test_slow();
    CHECK(mistakes == 0);
    drivers_stop();
    test_end();
}

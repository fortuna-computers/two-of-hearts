/* /dev/keyboard/settings and /dev/mouse/settings, from a change to what is typed and to the card. With the
 * argument "wrong", the card has settings that can't be right; with "no-card", there is none. */
#include "settings-tests.h"

#include "build/tests.h"
#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "input/input.h"
#include "input/message.h"
#include "module.h"
#include "part.h"

#define KEYBOARD "/dev/keyboard/settings"
#define MOUSE "/dev/mouse/settings"
#define USER "/sd/settings/system"
#define LAYOUTS "layouts = [\"us\", \"us-intl\", \"br\", \"gb\", \"de\", \"fr\", \"es\", \"it\", \"pt\"]\n"
#define SAVE_US 2000000u

enum { A = 4, Q = 20 };

static Database *keys, *mouse;

/* ---- The devices ---- */

static Error start_nothing(void) { return OK; }
static void stop_nothing(void) {}

static KeyboardDriver keyboard_driver = {
    .common = { .part = { .name = "keys" }, .type = "keyboard", .start = start_nothing, .stop = stop_nothing },
};
static MouseDriver mouse_driver = {
    .common = { .part = { .name = "mice" }, .type = "mouse", .start = start_nothing, .stop = stop_nothing },
};
static Device *keyboard_device, *mouse_device;

static Stream *open_events(const char *path)
{
    Stream *events = NULL;

    CHECK(stream_open(path, OPEN_READ, &events, 0) == OK);
    return events;
}

static bool reads(Stream *events, const char *expected)
{
    char text[MESSAGE_SIZE + 1];
    size_t got = 0;
    Error e = stream_read(events, text, MESSAGE_SIZE, &got, SOON_US / 1000);

    text[e == OK ? got : 0] = '\0';
    return strcmp(text, expected) == 0;
}

/* Pressing Q gives these. */
static bool types(Stream *events, const char *press, const char *release)
{
    keyboard_key_event(keyboard_device, Q, true);
    bool good = reads(events, press);
    keyboard_key_event(keyboard_device, Q, false);
    return reads(events, release) && good;
}

static bool moves(Stream *events, int x, const char *expected)
{
    mouse_move_event(mouse_device, x, 0);
    return reads(events, expected);
}

/* ---- Help ---- */

static Error change(Database *db, DbChange change)
{
    Error e = db_change(db, &change);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

static Error set_text(const char *key, const char *value)
{
    return change(keys, (DbChange){ .action = DB_SET, .key = key,
                                    .value = { .type = DB_TEXT, .text = (char *)value } });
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

static Error set_part(const char *name, const char *text)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("input"), name, &value));
    CHECK(value_from_text(value.row, text, &data) == OK);
    return part_value_change(&value, &data);
}

static bool saved(const char *key, int64_t expected)
{
    Database *file;
    int64_t value = -1;

    if (db_open(USER, OPEN_READ, &file, NULL, 0) != OK)
        return false;
    db_get_int(file, key, &value);
    db_abandon(file);
    return value == expected;
}

static bool saved_layout(const char *expected)
{
    Database *file;
    char text[16] = "";

    if (db_open(USER, OPEN_READ, &file, NULL, 0) != OK)
        return false;
    db_get_text(file, "input/layout", text, sizeof text, NULL);
    db_abandon(file);
    return strcmp(text, expected) == 0;
}

static bool all_are(const char *layout, int64_t delay, int64_t rate, int64_t speed)
{
    return text_is(keys, "layout", layout) && input_layout() == layout_find(layout) &&
           int_of(keys, "repeat_delay") == delay && int_of(keys, "repeat_rate") == rate &&
           int_of(mouse, "speed") == speed;
}

/* ---- The values ---- */

static void test_reading(void)
{
    CHECK(all_are("br", 400, 20, 150));
    CHECK(file_is(KEYBOARD, "layout = \"br\"\nrepeat_delay = 400\nrepeat_rate = 20\n" LAYOUTS));
    CHECK(file_is(MOUSE, "speed = 150\n"));
    CHECK(type_is(keys, "layouts", DB_LIST) && text_is(keys, "layouts/0", "us") && text_is(keys, "layouts/8", "pt"));
    CHECK(type_error(keys, "layouts/9") == ERROR_NOT_FOUND && type_error(keys, "layouts/00") == ERROR_NOT_FOUND);
    CHECK(type_error(keys, "none") == ERROR_NOT_FOUND && type_error(keys, "speed") == ERROR_NOT_FOUND);
    CHECK(type_error(mouse, "layout") == ERROR_NOT_FOUND && type_error(mouse, "layouts") == ERROR_NOT_FOUND);
}

static void test_folder(const char *path)
{
    Database *folder = open_db(path, OPEN_READ);
    Database *none;
    char inside[64];

    CHECK(type_is(folder, "events", DB_OBJECT) && text_is(folder, "events/type", "stream"));
    CHECK(type_is(folder, "settings", DB_OBJECT) && text_is(folder, "settings/type", "database"));
    CHECK(type_error(folder, "setting") == ERROR_NOT_FOUND);
    CHECK(db_close(folder) == OK);
    snprintf(inside, sizeof inside, "%s/settings/x", path);
    CHECK(db_open(inside, OPEN_READ, &none, NULL, 0) == ERROR_FILE_NOT_FOLDER);
    snprintf(inside, sizeof inside, "%s/settings", path);
    CHECK(db_open(inside, OPEN_WRITE | OPEN_NEW, &none, NULL, 0) == ERROR_FILE_EXISTS);
}

static void test_limits(void)
{
    static const struct {
        const char *key;
        int64_t least, most;
    } limits[] = { { "repeat_delay", 100, 2000 }, { "repeat_rate", 0, 60 }, { "speed", 10, 1000 } };

    for (int i = 0; i < 3; i++) {
        Database *db = i == 2 ? mouse : keys;
        const char *key = limits[i].key;

        CHECK(set_and_flush(db, key, limits[i].least - 1) == OK && int_of(db, key) == limits[i].least);
        CHECK(set_and_flush(db, key, limits[i].most + 1) == OK && int_of(db, key) == limits[i].most);
        CHECK(set_and_flush(db, key, INT64_MIN) == OK && int_of(db, key) == limits[i].least);
        CHECK(set_and_flush(db, key, INT64_MAX) == OK && int_of(db, key) == limits[i].most);
        CHECK(set_and_flush(db, key, limits[i].least + 1) == OK && int_of(db, key) == limits[i].least + 1);
    }
}

static void test_refused(void)
{
    CHECK(set_text("layout", "us") == OK && set_and_flush(keys, "repeat_delay", 500) == OK);
    CHECK(set_and_flush(keys, "repeat_rate", 30) == OK && set_and_flush(mouse, "speed", 100) == OK);

    CHECK(set_text("layout", "nothing") == ERROR_BAD_REQUEST && set_text("layout", "") == ERROR_BAD_REQUEST);
    CHECK(set_and_flush(keys, "layout", 1) == ERROR_BAD_REQUEST);
    CHECK(set_text("repeat_rate", "20") == ERROR_BAD_REQUEST);
    CHECK(set_text("none", "us") == ERROR_NOT_FOUND && set_and_flush(mouse, "none", 1) == ERROR_NOT_FOUND);
    CHECK(set_text("layouts", "us") == ERROR_NOT_SUPPORTED && set_text("layouts/0", "xx") == ERROR_NOT_SUPPORTED);
    CHECK(change(keys, (DbChange){ .action = DB_REMOVE, .key = "layout" }) == ERROR_NOT_SUPPORTED);
    CHECK(change(keys, (DbChange){ .action = DB_REMOVE, .key = "layouts/0" }) == ERROR_NOT_SUPPORTED);
    CHECK(change(mouse, (DbChange){ .action = DB_REMOVE, .key = "speed" }) == ERROR_NOT_SUPPORTED);
    CHECK(all_are("us", 500, 30, 100));

    /* All or nothing. */
    CHECK(db_set_text(keys, "layout", "fr") == OK && db_set_int(keys, "repeat_rate", 5) == OK);
    CHECK(db_set_text(keys, "repeat_delay", "x") == OK && db_flush(keys) == ERROR_BAD_REQUEST);
    db_undo(keys);
    CHECK(all_are("us", 500, 30, 100));
    CHECK(db_set_text(keys, "layout", "fr") == OK && db_set_int(keys, "repeat_rate", 5) == OK);
    CHECK(db_flush(keys) == OK && all_are("fr", 500, 5, 100));

    CHECK(try_put(KEYBOARD, "layout = \"us\"\nrepeat_delay = 500\nrepeat_rate = 6\n" LAYOUTS) == OK);
    CHECK(all_are("us", 500, 6, 100));
}

/* ---- What they do ---- */

static void test_layout(void)
{
    Stream *events = open_events("/dev/keyboard/events");

    CHECK(set_and_flush(keys, "repeat_rate", 0) == OK); /* a busy PC may take long between press and release */
    CHECK(set_text("layout", "us") == OK && types(events, "Q+ q", "Q- q"));
    CHECK(set_text("layout", "fr") == OK && types(events, "A+ a", "A- a"));
    CHECK(set_part("layout", "de") == OK && types(events, "Q+ q", "Q- q"));
    CHECK(stream_close(events) == OK);
}

/* The time of the first repeat is never too early, however busy the PC is. */
static void test_repeats(void)
{
    Stream *events = open_events("/dev/keyboard/events");

    CHECK(set_text("layout", "us") == OK && set_and_flush(keys, "repeat_rate", 60) == OK);
    CHECK(set_and_flush(keys, "repeat_delay", 700) == OK);
    uint64_t start_us = time_now_us();
    keyboard_key_event(keyboard_device, A, true);
    CHECK(reads(events, "A+ a") && reads(events, "A* a") && time_now_us() - start_us >= 700000);
    CHECK(set_and_flush(keys, "repeat_rate", 0) == OK); /* at once, with the key still held */
    thread_sleep(100);
    while (heard_of(events))
        CHECK(reads(events, "A* a"));
    thread_sleep(200);
    CHECK(!heard_of(events));
    keyboard_key_event(keyboard_device, A, false);
    CHECK(reads(events, "A- a") && stream_close(events) == OK);
}

static void test_speed(void)
{
    Stream *events = open_events("/dev/mouse/events");

    CHECK(set_and_flush(mouse, "speed", 100) == OK && moves(events, 10, "10 0"));
    CHECK(set_and_flush(mouse, "speed", 300) == OK && moves(events, 10, "30 0"));
    CHECK(set_part("speed", "50") == OK && moves(events, 10, "5 0"));
    CHECK(stream_close(events) == OK);
}

/* ---- The card ---- */

static void test_saving(void)
{
    uint64_t start_us = time_now_us();

    CHECK(set_text("layout", "us-intl") == OK && set_and_flush(keys, "repeat_delay", 300) == OK);
    CHECK(set_and_flush(keys, "repeat_rate", 99) == OK && set_and_flush(mouse, "speed", 200) == OK);
    bool early = saved("input/mouse_speed", 200);
    CHECK(!early || time_now_us() - start_us >= SAVE_US);
    WAIT_SOON(saved_layout("us-intl") && saved("input/repeat_delay", 300) && saved("input/repeat_rate", 60) &&
              saved("input/mouse_speed", 200));
    CHECK(saved_layout("us-intl") && saved("input/repeat_delay", 300) && saved("input/repeat_rate", 60));
    CHECK(saved("input/mouse_speed", 200) && time_now_us() - start_us >= SAVE_US);
}

/* As `set input.layout br` in kshell: saved too, and who subscribed is told. */
static void test_part(void)
{
    static const struct {
        const char *name, *key, *value, *wrong;
    } values[] = {
        { "layout", "layout", "br", "nothing" },
        { "repeat_delay", "repeat_delay", "250", "2001" },
        { "repeat_rate", "repeat_rate", "15", "61" },
        { "speed", "speed", "80", "9" },
    };

    for (int i = 0; i < 4; i++) {
        Stream *changes = subscribe(i == 3 ? mouse : keys, values[i].key);

        CHECK(set_part(values[i].name, values[i].wrong) == ERROR_BAD_REQUEST && !heard_of(changes));
        CHECK(set_part(values[i].name, values[i].value) == OK && heard_of(changes));
        CHECK(stream_close(changes) == OK);
    }
    CHECK(all_are("br", 250, 15, 80));
    WAIT_SOON(saved_layout("br") && saved("input/repeat_delay", 250) && saved("input/repeat_rate", 15) &&
              saved("input/mouse_speed", 80));
    CHECK(saved_layout("br") && saved("input/repeat_delay", 250) && saved("input/repeat_rate", 15));
    CHECK(saved("input/mouse_speed", 80));
}

static void test_no_card(void)
{
    static const char line[] = "settings: ERROR: input/layout not saved: no card to save the settings on\n";

    CHECK(all_are("us", 500, 30, 100) && set_text("layout", "it") == OK);
    WAIT_SOON(logged(line) == 1);
    CHECK(logged(line) == 1 && all_are("it", 500, 30, 100));
}

/* A text that isn't a layout, or a value of another type, is the default. A number is brought to its limit. */
static void test_wrong(void)
{
    CHECK(all_are("us", 500, 60, 10));
    CHECK(logged("input: ERROR: input/layout ignored: there is no layout \"dvorak\"\n") == 1);
    CHECK(logged("settings: ERROR: input/repeat_delay ignored: ") == 1);
}

void kernel_main(void)
{
    static Driver *const all[] = { &driver.common, &keyboard_driver.common, &mouse_driver.common, NULL };
    bool with_card = strcmp(test_argument, "no-card") != 0, wrong = strcmp(test_argument, "wrong") == 0;

    make_card(&cards[0], 8000, 2); /* 4 MB */
    cards[0].inserted_at_start = with_card;
    resolver_init();
    modules_init();
    drivers_start(all);
    fs_start();
    keyboard_device = device_add(&keyboard_driver.common, "keyboard", NULL);
    mouse_device = device_add(&mouse_driver.common, "mouse", NULL);
    if (with_card) {
        create("/sd", "settings", NULL);
        put_file(USER, wrong ? "[input]\nlayout = \"dvorak\"\nrepeat_delay = \"long\"\nrepeat_rate = 1000\n"
                               "mouse_speed = -5\n"
                             : "[input]\nlayout = \"br\"\nrepeat_delay = 400\nrepeat_rate = 20\nmouse_speed = 150\n");
    }

    /* Before the settings: the defaults, and a change isn't saved. */
    keys = open_db(KEYBOARD, OPEN_WRITE);
    mouse = open_db(MOUSE, OPEN_WRITE);
    CHECK(all_are("us", 500, 30, 100));
    CHECK(set_text("layout", "pt") == OK && set_part("repeat_rate", "7") == OK && all_are("pt", 500, 7, 100));

    settings_start();
    if (wrong) {
        test_wrong();
    } else if (with_card) {
        test_reading();
        test_folder("/dev/keyboard");
        test_folder("/dev/mouse");
        test_limits();
        test_refused();
        test_layout();
        test_repeats();
        test_speed();
        test_saving();
        test_part();
    } else {
        test_no_card();
    }
    CHECK(db_close(keys) == OK && db_close(mouse) == OK);
    drivers_stop();
    test_end();
}

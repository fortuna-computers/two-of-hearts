/* /dev/mouse/events: from fake mice, and from those who write, to the one who reads. */
#include "database.h"
#include "devices/keyboard.h"
#include "devices/mouse.h"
#include "input/events.h"
#include "input/input.h"
#include "input/mouse.h"
#include "part.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define EVENTS "/dev/mouse/events"
#define KEYS "/dev/keyboard/events"
#define SOON_MS (SOON_US / 1000)
#define STACK 8192

enum { LEFT = 1, RIGHT, MIDDLE };

static Error start(void) { return OK; }
static void stop(void) {}

static atomic_uint lights_set;

static Error set_lights(Device *d, unsigned lights)
{
    (void)d, (void)lights;
    atomic_fetch_add(&lights_set, 1);
    return OK;
}

static MouseDriver driver = {
    .common = { .part = { .name = "fake" }, .type = "mouse", .start = start, .stop = stop },
};
static KeyboardDriver keys_driver = {
    .common = { .part = { .name = "keys" }, .type = "keyboard", .start = start, .stop = stop },
    .set_lights = set_lights,
};
static Device *one, *two, *keyboard;

static Device *plug(Driver *of, const char *name)
{
    Device *d = device_add(of, name, NULL);

    CHECK(d != NULL);
    return d;
}

static void click(Device *d, unsigned button)
{
    mouse_button_event(d, button, true);
    mouse_button_event(d, button, false);
}

/* ---- The stream ---- */

static Stream *open_path(const char *path, unsigned how)
{
    Stream *s = NULL;

    CHECK(stream_open(path, how, &s, 0) == OK);
    if (!s)
        test_end();
    return s;
}

static Stream *open_to(unsigned how)
{
    return open_path(EVENTS, how);
}

/* The next messages are these, with a "|" after each. */
static void check_reads(int line, Stream *s, const char *expected)
{
    while (*expected) {
        char text[MESSAGE_SIZE + 1], message[100];
        size_t got = 0, size = strcspn(expected, "|");
        Error e = stream_read(s, text, MESSAGE_SIZE, &got, SOON_MS);

        text[e == OK ? got : 0] = '\0';
        if (e != OK || got != size || memcmp(text, expected, size) != 0) {
            snprintf(message, sizeof message, "expected \"%.*s\", found \"%s\" (%s)", (int)size, expected,
                     text, error_text(e));
            test_check(false, __FILE__, line, message);
            return;
        }
        expected += size + 1;
    }
}
#define READS(s, expected) check_reads(__LINE__, s, expected)

/* Nothing came before this. */
#define NOTHING_ELSE(s) (click(one, 32), READS(s, "32+|32-|"))

static Error read_now(Stream *s)
{
    char text[MESSAGE_SIZE];

    return stream_read(s, text, sizeof text, NULL, 0);
}

static Error write_text(Stream *s, const char *text)
{
    return stream_write(s, text, strlen(text), NULL, 0);
}

static Error set_speed(unsigned speed)
{
    PartValue value;

    CHECK(part_value_find(part_find("input"), "speed", &value));
    return part_value_change(&value, &(ValueData){ .type = VALUE_UNSIGNED, .unsigned_number = speed });
}

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("input"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.type == VALUE_BOOL ? data.boolean : (unsigned)data.unsigned_number;
}

/* All that the mice sent until now has been handled. The thread empties the queue of the mice before it sets
 * the lights of a new keyboard; it may be in the middle of that for an older reason, so twice. */
static void settle(void)
{
    for (int i = 0; i < 2; i++) {
        unsigned before = atomic_load(&lights_set);
        Device *newest = plug(&keys_driver.common, "newest");

        WAIT_SOON(atomic_load(&lights_set) >= before + 2); /* those of `keyboard` too */
        CHECK(atomic_load(&lights_set) >= before + 2);
        device_remove(newest);
    }
}

static void click_many(Device *d, int times)
{
    for (int i = 0; i < times; i++) {
        click(d, LEFT);
        if (i % 16 == 15) /* the queue of the interrupts is never full */
            settle();
    }
}

/* ---- The messages ---- */

static void test_devices(void)
{
    Stream *s = open_to(OPEN_READ);

    mouse_move_event(one, 12, -3);
    READS(s, "12 -3|");
    mouse_move_event(one, 0, 0);
    click(one, LEFT);
    click(one, RIGHT);
    click(one, MIDDLE);
    click(one, 4);
    READS(s, "l+|l-|r+|r-|m+|m-|4+|4-|");
    mouse_wheel_event(one, 1);
    mouse_wheel_event(one, -2);
    mouse_wheel_event(one, 0);
    READS(s, "w+|w-|w-|");
    mouse_wheel_event(one, 100);
    READS(s, "w+|w+|w+|w+|w+|w+|w+|w+|");
    mouse_wheel_event(one, INT32_MIN);
    READS(s, "w-|w-|w-|w-|w-|w-|w-|w-|");
    /* What makes no sense. */
    click(one, 0);
    click(one, 33);
    mouse_button_event(one, LEFT, false);
    mouse_button_event(one, LEFT, true);
    mouse_button_event(one, LEFT, true);
    mouse_button_event(one, LEFT, false);
    READS(s, "l+|l-|");
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

static void test_writing(void)
{
    static const char *const good[] = {
        "12 -3", "l+", "0 0", "@412 230", "l-", "@0 0", "m+", "m-", "r+", "r-", "4+", "4-", "32+", "32-", "w+",
        "w-", "-32767 -32767", "w+", "32767 32767", "@32767 32767", "l-",
    };
    static const char *const bad[] = {
        "", "1", "12", "12 ", " 12", "1 2 3", "1  2", "1 2 ", "+1 2", "1.5 2", "- 2", "1 -", "--1 2", "@", "@1",
        "@-1 2", "@1 -2", "@ 1 2", "@@1 2", "@1 2+", "x+", "33+", "0+", "1+", "3+", "-4+", "l", "l*", "w", "w*",
        "L+", "ll+", "l+ ", "l+s", "l+ a", "+", "++", "40000 0", "0 -32768", "99999999999 0", "A+ a", "1\n2",
        "1234567 12345678",
    };
    Stream *s = open_to(OPEN_READ), *writer = open_to(OPEN_WRITE);
    char expected[MESSAGE_SIZE + 2];

    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        test_check(write_text(writer, good[i]) == OK, __FILE__, __LINE__, good[i]);
        snprintf(expected, sizeof expected, "%s|", good[i]);
        READS(s, expected);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        test_check(write_text(writer, bad[i]) == ERROR_BAD_REQUEST, __FILE__, __LINE__, bad[i]);
    CHECK(stream_write(writer, "1 2\0", 4, NULL, 0) == ERROR_BAD_REQUEST);

    /* The speed is only for the mice. */
    CHECK(set_speed(300) == OK);
    CHECK(write_text(writer, "5 5") == OK);
    READS(s, "5 5|");
    CHECK(set_speed(100) == OK);

    /* The last one that closes lets go of the buttons, and the wheel isn't held. */
    CHECK(write_text(writer, "l+") == OK && write_text(writer, "w+") == OK && write_text(writer, "5+") == OK);
    READS(s, "l+|w+|5+|");
    CHECK(stream_close(writer) == OK);
    READS(s, "5-|l-|");

    writer = open_to(OPEN_WRITE);
    for (int i = 0; i < EVENTS_WRITTEN; i++)
        CHECK(write_text(writer, "l+") == OK);
    CHECK(write_text(writer, "r+") == ERROR_BAD_REQUEST);
    CHECK(write_text(writer, "w+") == OK && write_text(writer, "1 1") == OK);
    CHECK(stream_close(writer) == OK && stream_close(s) == OK);
}

/* ---- Joining ---- */

static void test_joining(void)
{
    Stream *s = open_to(OPEN_READ), *writer = open_to(OPEN_WRITE);

    for (int i = 0; i < 1000; i++)
        mouse_move_event(one, 3, i % 2 == 0 ? -2 : 1);
    settle();
    READS(s, "3000 -500|");
    NOTHING_ELSE(s);

    mouse_move_event(one, 1, 1);
    mouse_move_event(two, 1, 1);
    settle();
    CHECK(write_text(writer, "10 10") == OK);
    mouse_button_event(two, LEFT, true);
    mouse_move_event(one, 2, 2);
    mouse_move_event(two, 3, 3);
    mouse_button_event(two, LEFT, false);
    settle();
    READS(s, "12 12|l+|5 5|l-|");

    CHECK(write_text(writer, "@1 1") == OK && write_text(writer, "@2 2") == OK);
    CHECK(write_text(writer, "3 3") == OK && write_text(writer, "@4 4") == OK);
    CHECK(write_text(writer, "w+") == OK && write_text(writer, "w+") == OK);
    READS(s, "@2 2|3 3|@4 4|w+|w+|");

    /* The limit of the sum, of either number, first in the stream and then in the queue of the interrupts. */
    CHECK(write_text(writer, "32000 0") == OK && write_text(writer, "767 0") == OK);
    CHECK(write_text(writer, "1 0") == OK && write_text(writer, "0 -32767") == OK);
    CHECK(write_text(writer, "0 -1") == OK);
    READS(s, "32767 0|1 -32767|0 -1|");
    for (int i = 0; i < 4; i++)
        mouse_move_event(one, -20000, 1);
    settle();
    READS(s, "-20000 1|-20000 1|-20000 1|-20000 1|");
    mouse_move_event(one, INT32_MAX, INT32_MIN);
    READS(s, "32767 -32767|");
    NOTHING_ELSE(s);

    /* When it is full, a movement still has room if the last one is a movement. */
    for (int i = 0; i < EVENTS_QUEUE - 1; i++)
        CHECK(write_text(writer, "w+") == OK);
    CHECK(write_text(writer, "1 1") == OK && write_text(writer, "w+") == ERROR_TIME_LIMIT);
    CHECK(write_text(writer, "1 1") == OK && write_text(writer, "@1 1") == ERROR_TIME_LIMIT);
    mouse_move_event(one, 1, 1);
    settle();
    for (int i = 0; i < EVENTS_QUEUE - 1; i++)
        READS(s, "w+|");
    READS(s, "3 3|");
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK && stream_close(writer) == OK);
}

/* ---- The speed ---- */

static void move_times(int times, int x, int y)
{
    for (int i = 0; i < times; i++)
        mouse_move_event(one, x, y);
    settle();
}

static void test_speed(void)
{
    Stream *s = open_to(OPEN_READ);

    CHECK(value_of("speed") == 100);
    CHECK(set_speed(9) == ERROR_BAD_REQUEST && set_speed(1001) == ERROR_BAD_REQUEST);
    CHECK(set_speed(50) == OK);
    move_times(1, 1, 0);
    CHECK(read_now(s) == ERROR_TIME_LIMIT); /* half a step says nothing yet */
    move_times(1, 1, 0);
    READS(s, "1 0|");
    for (int i = 0; i < 10; i++)
        move_times(1, -1, 1);
    READS(s, "-5 5|");
    CHECK(set_speed(300) == OK);
    move_times(1, 2, -3);
    READS(s, "6 -9|");
    CHECK(set_speed(10) == OK);
    move_times(1, 9, -9);
    CHECK(read_now(s) == ERROR_TIME_LIMIT);
    move_times(1, 1, -1);
    READS(s, "1 -1|");
    CHECK(set_speed(1000) == OK);
    move_times(1, 5000, -1); /* more than a message can have */
    READS(s, "32767 -10|17233 0|");
    CHECK(set_speed(100) == OK);
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

/* ---- Who reads ---- */

static void test_opening(void)
{
    Stream *reader, *other, *writer;
    Database *folder;
    char text[MESSAGE_SIZE];

    CHECK(value_of("mice") == 2 && !value_of("mouse_in_use"));
    CHECK(stream_open("/dev/mouse", OPEN_READ, &other, 0) == ERROR_WRONG_TYPE);
    CHECK(db_open("/dev/mouse", OPEN_READ, &folder, NULL, 0) == OK);
    CHECK(db_get_text(folder, "events/type", text, sizeof text, NULL) == OK && strcmp(text, "stream") == 0);
    CHECK(db_close(folder) == OK);

    writer = open_to(OPEN_WRITE);
    for (int i = 0; i < 2 * EVENTS_QUEUE; i++) /* without a reader, all is dropped */
        CHECK(write_text(writer, "w+") == OK);
    CHECK(write_text(writer, "r+") == OK);
    mouse_move_event(one, 1, 1);
    mouse_button_event(one, LEFT, true);
    settle();
    reader = open_to(OPEN_READ);
    CHECK(value_of("mouse_in_use") && !value_of("keyboard_in_use"));
    CHECK(stream_open(EVENTS, OPEN_READ, &other, 0) == ERROR_IN_USE && !other);
    CHECK(read_now(writer) == ERROR_NOT_SUPPORTED);
    CHECK(read_now(reader) == ERROR_TIME_LIMIT);
    mouse_button_event(one, LEFT, false); /* this reader didn't see them pressed */
    CHECK(write_text(writer, "r-") == OK);
    NOTHING_ELSE(reader);
    CHECK(stream_close(writer) == OK && stream_close(reader) == OK && !value_of("mouse_in_use"));
}

/* ---- Mice that leave, and losing ---- */

static void test_two_mice(void)
{
    Stream *s = open_to(OPEN_READ);

    mouse_button_event(one, LEFT, true);
    mouse_button_event(two, LEFT, true);
    mouse_button_event(two, 5, true);
    mouse_button_event(one, LEFT, false);
    READS(s, "l+|l+|5+|l-|");
    device_remove(two);
    READS(s, "5-|l-|");
    CHECK(value_of("mice") == 1);
    two = plug(&driver.common, "two");
    CHECK(value_of("mice") == 2);
    mouse_button_event(two, LEFT, false);
    NOTHING_ELSE(s);

    for (unsigned i = 1; i <= 20; i++) { /* 32 held at most */
        mouse_button_event(one, i, true);
        mouse_button_event(two, i, true);
    }
    settle();
    for (int i = 0; i < EVENTS_DEVICES; i++)
        CHECK(read_now(s) == OK);
    CHECK(read_now(s) == ERROR_TIME_LIMIT);
    for (unsigned i = 1; i <= 20; i++) {
        mouse_button_event(one, i, false);
        mouse_button_event(two, i, false);
    }
    settle();
    for (int i = 0; i < EVENTS_DEVICES; i++)
        CHECK(read_now(s) == OK);
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

static void test_losing(void)
{
    Stream *s = open_to(OPEN_READ), *writer = open_to(OPEN_WRITE), *keys = open_path(KEYS, OPEN_READ);

    keyboard_key_event(keyboard, 4, true);
    mouse_button_event(two, RIGHT, true);
    settle();
    CHECK(write_text(writer, "m+") == OK);
    READS(s, "r+|m+|");
    click_many(one, EVENTS_QUEUE / 2 + 1);
    settle();
    CHECK(read_now(s) == ERROR_STREAM_LOST);
    READS(s, "r-|m-|");
    mouse_button_event(two, RIGHT, false); /* released already */
    CHECK(write_text(writer, "m-") == OK);
    while (read_now(s) == OK) /* a click that came after the loss */
        ;
    settle();
    while (read_now(s) == OK)
        ;
    NOTHING_ELSE(s);

    keyboard_key_event(keyboard, 4, false);
    READS(keys, "A+ a|A- a|"); /* it lost nothing */
    CHECK(value_of("lost") == 0);
    CHECK(stream_close(s) == OK && stream_close(writer) == OK && stream_close(keys) == OK);
}

/* ---- Threads ---- */

static atomic_int busy;
static atomic_bool enough;

static void run_device(void *arg)
{
    for (unsigned i = 0; !atomic_load(&enough); i++) {
        mouse_move_event(arg, 1, 0);
        click(arg, LEFT);
        if (i % 8 == 0)
            thread_sleep(1);
    }
    atomic_fetch_sub(&busy, 1);
}

static void run_writer(void *arg)
{
    (void)arg;
    while (!atomic_load(&enough)) {
        Stream *writer = open_to(OPEN_WRITE);

        for (int i = 0; i < 10; i++) {
            CHECK(stream_write(writer, "1 0", 3, NULL, SOON_MS) == OK);
            CHECK(stream_write(writer, "r+", 2, NULL, SOON_MS) == OK); /* the close releases them */
        }
        CHECK(stream_close(writer) == OK);
        thread_sleep(1);
    }
    atomic_fetch_sub(&busy, 1);
}

/* No reader sees the release of what it didn't see pressed. */
static void read_some(Stream *s, int count)
{
    int held[128] = { 0 };

    for (int i = 0; i < count; i++) {
        char text[MESSAGE_SIZE] = "";
        size_t size = 0;
        Error e = stream_read(s, text, sizeof text, &size, SOON_MS);

        if (e == ERROR_STREAM_LOST)
            continue;
        CHECK(e == OK && size >= 2);
        if (e != OK || size != 2)
            continue; /* a movement */
        int *button = &held[(unsigned char)text[0] % 128];
        *button += text[1] == '+' ? 1 : -1;
        CHECK(*button >= 0);
    }
}

static void test_threads(void)
{
    atomic_store(&busy, 3);
    CHECK(thread_create("device 1", run_device, one, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("device 2", run_device, two, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("writer", run_writer, NULL, STACK, PRIORITY_NORMAL));
    for (int i = 0; i < 500; i++) {
        Stream *s = open_to(OPEN_READ);

        read_some(s, i % 100 == 0 ? 500 : i % 7);
        CHECK(stream_close(s) == OK);
    }
    atomic_store(&enough, true);
    WAIT_SOON(atomic_load(&busy) == 0);
    CHECK(atomic_load(&busy) == 0);
    settle();
    test_devices(); /* nothing is held */
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &driver.common, &keys_driver.common, NULL };

    resolver_init();
    input_module_init();
    drivers_start(drivers);
    one = plug(&driver.common, "one");
    two = plug(&driver.common, "two");
    keyboard = plug(&keys_driver.common, "keyboard");
    PartValue repeats;
    CHECK(part_value_find(part_find("input"), "repeat_rate", &repeats));
    CHECK(part_value_change(&repeats, &(ValueData){ .type = VALUE_UNSIGNED }) == OK);
    test_devices();
    test_writing();
    test_joining();
    test_speed();
    test_opening();
    test_two_mice();
    test_losing();
    test_threads();
    drivers_stop();
    test_end();
}

/* /dev/keyboard/events: from fake keyboards, and from those who write, to the one who reads. */
#include "database.h"
#include "devices/keyboard.h"
#include "input/events.h"
#include "input/input.h"
#include "input/keyboard.h"
#include "part.h"
#include "resolver.h"
#include "stream.h"
#include "test.h"

#define EVENTS "/dev/keyboard/events"
#define SOON_MS (SOON_US / 1000)
#define STACK 8192

/* USB's numbers. */
enum {
    A = 4, B = 5, Q = 20, ONE = 30, ENTER = 40, SPACE = 44, QUOTE = 52, CAPS = 57, SCROLL = 71, DEL = 76,
    NUM = 83, PAD_7 = 95, F13 = 104, F24 = 115, MUTE = 127, CTRL = 224, SHIFT, ALT, WINDOWS,
    RIGHT_CTRL, RIGHT_SHIFT, RIGHT_ALT, RIGHT_WINDOWS,
};

/* ---- The keyboards ---- */

typedef struct {
    Device *device;
    atomic_uint lights, changes;
} Keyboard;
static Keyboard left, right, third;
static Keyboard newest; /* only for settle */

static Error set_lights(Device *d, unsigned lights)
{
    Keyboard *k = d->driver_data;

    atomic_store(&k->lights, lights);
    atomic_fetch_add(&k->changes, 1);
    return OK;
}

static Error start(void);
static void stop(void) {}

static KeyboardDriver driver = {
    .common = { .part = { .name = "fake" }, .type = "keyboard", .start = start, .stop = stop },
    .set_lights = set_lights,
};
/* Without lights. */
static KeyboardDriver simple_driver = {
    .common = { .part = { .name = "simple" }, .type = "keyboard", .start = start, .stop = stop },
};

static Error start(void)
{
    return OK;
}

static void plug(Keyboard *k, KeyboardDriver *of, const char *name)
{
    k->device = device_add(&of->common, name, k);
    CHECK(k->device != NULL);
}

static void down(Keyboard *k, uint16_t key) { keyboard_key_event(k->device, key, true); }
static void up(Keyboard *k, uint16_t key) { keyboard_key_event(k->device, key, false); }

static void hit(Keyboard *k, uint16_t key)
{
    down(k, key);
    up(k, key);
}

/* ---- The stream ---- */

static Stream *open_to(unsigned how)
{
    Stream *s = NULL;

    CHECK(stream_open(EVENTS, how, &s, 0) == OK);
    if (!s)
        test_end();
    return s;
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

/* Nothing came before this: what the thread `input` still has to do is done too. */
#define NOTHING_ELSE(s) (hit(&left, F24), READS(s, "F24+|F24-|"))

static Error read_now(Stream *s)
{
    char text[MESSAGE_SIZE];

    return stream_read(s, text, sizeof text, NULL, 0);
}

static Error write_text(Stream *s, const char *text)
{
    return stream_write(s, text, strlen(text), NULL, 0);
}

static Error set(const char *name, const char *text)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("input"), name, &value));
    CHECK(value_from_text(value.row, text, &data) == OK);
    return part_value_change(&value, &data);
}

static unsigned value_of(const char *name)
{
    PartValue value;
    ValueData data;

    CHECK(part_value_find(part_find("input"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.type == VALUE_BOOL ? data.boolean : (unsigned)data.unsigned_number;
}

/* All that was sent until now has been handled, with or without a reader: a new keyboard gets its lights
 * only after that. */
static void settle(void)
{
    unsigned before = atomic_load(&newest.changes);

    plug(&newest, &driver, "newest");
    WAIT_SOON(atomic_load(&newest.changes) != before);
    CHECK(atomic_load(&newest.changes) != before);
    device_remove(newest.device);
}

/* So many times B, with pauses, so that the queue of the interrupts is never full. */
static void hit_many(Keyboard *k, int times)
{
    for (int i = 0; i < times; i++) {
        hit(k, B);
        if (i % 16 == 15)
            settle();
    }
}

/* ---- The messages ---- */

static void test_messages(void)
{
    Stream *s = open_to(OPEN_READ);

    hit(&left, A);
    READS(s, "A+ a|A- a|");
    down(&left, SHIFT);
    hit(&left, A);
    down(&left, A);
    up(&left, SHIFT); /* before the letter, which keeps its character */
    up(&left, A);
    READS(s, "LS+s|A+s A|A-s A|A+s A|LS-|A- A|");
    hit(&left, SPACE);
    hit(&left, ENTER);
    hit(&left, DEL);
    READS(s, "SP+  |SP-  |EN+|EN-|DL+|DL-|");

    down(&left, WINDOWS);
    down(&left, RIGHT_ALT); /* on "us" it is another Alt */
    down(&left, CTRL);
    down(&left, RIGHT_SHIFT);
    hit(&left, DEL);
    hit(&left, A);
    READS(s, "LW+w|RA+aw|LC+caw|RS+scaw|DL+scaw|DL-scaw|A+scaw|A-scaw|");
    up(&left, WINDOWS);
    up(&left, RIGHT_ALT);
    up(&left, CTRL);
    up(&left, RIGHT_SHIFT);
    READS(s, "LW-sca|RA-sc|LC-s|RS-|");

    /* What makes no sense, or has no name. */
    down(&left, A);
    down(&left, A);
    up(&left, B);
    hit(&left, MUTE);
    hit(&left, 0);
    hit(&left, 0xffff);
    up(&left, A);
    READS(s, "A+ a|A- a|");
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

static void test_two_keyboards(void)
{
    Stream *s = open_to(OPEN_READ);

    down(&left, SHIFT);
    hit(&right, A);
    READS(s, "LS+s|A+s A|A-s A|");
    down(&right, SHIFT);
    up(&left, SHIFT);
    READS(s, "LS+s|LS-s|"); /* the other one is still held */
    up(&right, SHIFT);
    down(&left, A);
    down(&right, A);
    up(&left, A);
    up(&right, A);
    READS(s, "LS-|A+ a|A+ a|A- a|A- a|");
    hit(&left, CAPS);
    hit(&right, A);
    hit(&right, CAPS);
    READS(s, "CL+|CL-|A+ A|A- A|CL+|CL-|");
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

static void test_layouts(void)
{
    Stream *s = open_to(OPEN_READ);

    CHECK(input_layout() == layout_find("us"));
    CHECK(set("layout", "nothing") == ERROR_BAD_REQUEST && input_layout() == layout_find("us"));
    CHECK(set("layout", "us-intl") == OK && input_layout() == layout_find("us-intl"));
    hit(&left, QUOTE);
    hit(&left, A);
    READS(s, "'+|'-|A+ á|A- á|");
    down(&left, RIGHT_ALT); /* it is for the third characters, and not an Alt */
    up(&left, RIGHT_ALT);
    READS(s, "RA+|RA-|");

    /* A dead key that waits is forgotten with its layout. A held key keeps its name. */
    hit(&left, QUOTE);
    down(&left, Q);
    READS(s, "'+|'-|Q+ q|");
    hit(&left, QUOTE);
    READS(s, "'+|'-|");
    CHECK(set("layout", "fr") == OK);
    up(&left, Q);
    hit(&left, Q);
    READS(s, "Q- q|A+ a|A- a|");
    CHECK(set("layout", "de") == OK);
    hit(&left, 48);
    READS(s, "++ +|+- +|");
    CHECK(set("layout", "us") == OK);

    hit(&left, PAD_7);
    hit(&left, NUM);
    hit(&left, PAD_7);
    hit(&left, NUM);
    READS(s, "K7+ 7|K7- 7|NL+|NL-|HM+|HM-|NL+|NL-|");
    CHECK(stream_close(s) == OK);
}

/* 32 at most: the others are as if nobody had pressed them. */
static void test_many_held(void)
{
    Stream *s = open_to(OPEN_READ);

    for (int i = 0; i < 20; i++) {
        down(&left, A + i);
        down(&right, A + i);
    }
    for (int i = 0; i < 16; i++) {
        char both[20];
        int name = 'A' + i, letter = 'a' + i;

        snprintf(both, sizeof both, "%c+ %c|%c+ %c|", name, letter, name, letter);
        READS(s, both);
    }
    for (int i = 19; i >= 16; i--) { /* these say nothing */
        up(&left, A + i);
        up(&right, A + i);
    }
    up(&left, A);
    hit(&left, F13);
    READS(s, "A- a|F13+|F13-|");
    for (int i = 0; i < 16; i++) {
        char one[10];

        up(&left, A + i); /* the first one again, which says nothing */
        up(&right, A + i);
        snprintf(one, sizeof one, "%c- %c|", 'A' + i, 'a' + i);
        READS(s, one);
        if (i > 0)
            READS(s, one);
    }
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

/* ---- Who reads ---- */

static void test_opening(void)
{
    Stream *reader, *other, *writer;
    Database *folder;
    char text[MESSAGE_SIZE];
    DbType type;
    size_t got;

    CHECK(value_of("keyboards") == 2 && !value_of("keyboard_in_use"));
    CHECK(stream_open("/dev/keyboard/x", OPEN_READ, &other, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(stream_open("/dev/keyboard/event", OPEN_READ, &other, 0) == ERROR_FILE_NOT_FOUND);
    CHECK(stream_open(EVENTS "/x", OPEN_READ, &other, 0) == ERROR_FILE_NOT_FOLDER);
    CHECK(stream_open("/dev/keyboard", OPEN_READ, &other, 0) == ERROR_WRONG_TYPE);
    CHECK(stream_open(EVENTS, OPEN_WRITE | OPEN_NEW, &other, 0) == ERROR_FILE_EXISTS);
    CHECK(db_open("/dev/keyboard", OPEN_READ, &folder, NULL, 0) == OK);
    CHECK(db_get_text(folder, "events/type", text, sizeof text, NULL) == OK && strcmp(text, "stream") == 0);
    CHECK(db_get_type(folder, "events", &type) == OK && type == DB_OBJECT);
    CHECK(db_get_type(folder, "x", &type) == ERROR_NOT_FOUND);
    CHECK(db_close(folder) == OK);

    reader = open_to(OPEN_READ);
    CHECK(value_of("keyboard_in_use"));
    CHECK(stream_open(EVENTS, OPEN_READ, &other, 0) == ERROR_IN_USE && !other);
    writer = open_to(OPEN_WRITE);
    other = open_to(OPEN_WRITE);
    CHECK(read_now(writer) == ERROR_NOT_SUPPORTED);
    CHECK(write_text(reader, "A+ a") == ERROR_FILE_READ_ONLY);
    CHECK(read_now(reader) == ERROR_TIME_LIMIT);
    CHECK(write_text(writer, "A+ a") == OK && write_text(other, "A- a") == OK);
    CHECK(stream_read(reader, text, 3, &got, 0) == ERROR_STREAM_MESSAGE_TOO_LONG && got == 4);
    READS(reader, "A+ a|A- a|");
    CHECK(stream_close(reader) == OK);
    CHECK(!value_of("keyboard_in_use"));
    reader = open_to(OPEN_READ);
    CHECK(stream_close(reader) == OK && stream_close(writer) == OK && stream_close(other) == OK);
}

static void test_no_reader(void)
{
    Stream *writer = open_to(OPEN_WRITE), *s;

    for (int i = 0; i < 2 * EVENTS_QUEUE; i++) {
        CHECK(write_text(writer, "B+ b") == OK);
        CHECK(write_text(writer, "B- b") == OK);
    }
    hit(&left, B);
    down(&left, A);
    down(&left, SHIFT);
    CHECK(write_text(writer, "Z+ z") == OK);
    settle();

    s = open_to(OPEN_READ);
    CHECK(read_now(s) == ERROR_TIME_LIMIT);
    up(&left, A); /* nobody was told that it was pressed */
    CHECK(write_text(writer, "Z- z") == OK);
    hit(&left, B);
    READS(s, "B+s B|B-s B|"); /* but the Shift counts */
    up(&left, SHIFT);
    NOTHING_ELSE(s);

    /* Nor is the next reader told of what this one was. */
    down(&left, A);
    CHECK(write_text(writer, "Z+ z") == OK);
    settle();
    CHECK(stream_close(s) == OK);
    s = open_to(OPEN_READ);
    CHECK(read_now(s) == ERROR_TIME_LIMIT);
    up(&left, A);
    CHECK(stream_close(writer) == OK);
    NOTHING_ELSE(s);
    CHECK(value_of("lost") == 0);
    CHECK(stream_close(s) == OK);
}

/* ---- Losing ---- */

static void test_losing(void)
{
    Stream *s = open_to(OPEN_READ), *writer = open_to(OPEN_WRITE);
    StreamWait wait = { s, WAIT_READ, false };

    down(&left, SHIFT);
    down(&left, A);
    down(&right, A);
    CHECK((settle(), write_text(writer, "Z+ z")) == OK);
    READS(s, "LS+s|A+s A|A+s A|Z+ z|");
    hit_many(&left, EVENTS_QUEUE / 2);
    up(&right, A); /* it doesn't fit */
    settle();
    CHECK(value_of("lost") == 1);
    CHECK(stream_wait(&wait, 1, 0) == OK && wait.ready);
    CHECK(read_now(s) == ERROR_STREAM_LOST);
    READS(s, "LS-|A- A|A- A|Z- z|");
    up(&left, A); /* what was released already says nothing more */
    CHECK(write_text(writer, "Z- z") == OK);
    hit(&left, B);
    up(&left, SHIFT);
    READS(s, "B+s B|B-s B|");
    NOTHING_ELSE(s);

    /* Twice before the reader looks: it is told once, and all is released all the same. */
    down(&left, A);
    READS(s, "A+ a|");
    hit_many(&right, EVENTS_QUEUE + 10);
    settle();
    CHECK(value_of("lost") >= 3);
    CHECK(read_now(s) == ERROR_STREAM_LOST);
    READS(s, "A- a|");
    up(&left, A);
    while (read_now(s) == OK)
        ;
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK && stream_close(writer) == OK);
}

static atomic_bool written;

static void write_one(void *arg)
{
    CHECK(stream_write(arg, "Y+ y", 4, NULL, FOREVER) == OK);
    atomic_store(&written, true);
}

static void write_in_thread(Stream *writer)
{
    atomic_store(&written, false);
    CHECK(thread_create("writer", write_one, writer, STACK, PRIORITY_NORMAL));
    thread_sleep(20);
    CHECK(!atomic_load(&written));
}

/* Who writes waits for room, and makes nobody lose anything. */
static void test_full_for_writer(void)
{
    Stream *s = open_to(OPEN_READ), *writer = open_to(OPEN_WRITE);
    unsigned lost = value_of("lost");

    for (int i = 0; i < EVENTS_QUEUE / 2; i++)
        CHECK(write_text(writer, "B+ b") == OK && write_text(writer, "B- b") == OK);
    CHECK(write_text(writer, "C+ c") == ERROR_TIME_LIMIT);
    write_in_thread(writer);
    READS(s, "B+ b|");
    WAIT_SOON(atomic_load(&written));
    CHECK(atomic_load(&written));
    CHECK(write_text(writer, "Y- y") == ERROR_TIME_LIMIT);

    write_in_thread(writer); /* and without a reader there is nothing to wait for */
    CHECK(stream_close(s) == OK);
    WAIT_SOON(atomic_load(&written));
    CHECK(atomic_load(&written) && value_of("lost") == lost);
    CHECK(stream_close(writer) == OK);

    /* The close can't wait. */
    s = open_to(OPEN_READ);
    writer = open_to(OPEN_WRITE);
    CHECK(write_text(writer, "X+ x") == OK);
    READS(s, "X+ x|");
    for (int i = 0; i < EVENTS_QUEUE / 2; i++)
        CHECK(write_text(writer, "B+ b") == OK && write_text(writer, "B- b") == OK);
    CHECK(stream_close(writer) == OK);
    CHECK(value_of("lost") == lost + 1 && read_now(s) == ERROR_STREAM_LOST);
    READS(s, "X- x|");
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

/* ---- Who writes ---- */

static void test_writing(void)
{
    static const char *const good[] = {
        "A+ é", "A- é", "++ +", "+- +", "-+", "--", "*+", "**", "*-", "Ç+sc Ç", "Ç-", "SP+  ", "SP-  ",
        "F24+scaw", "F24-", "K.+ .", "K.- .", "DL+", "DL*", "DL-", "€+ \xf0\x9f\x98\x80", "€-", "A- a",
    };
    static const char *const bad[] = {
        "", "A", "+", "+a", "A+x", "A+ss", "A+S", "ZZ+", "F25+", "a b+", "A+ ab", "A+ ", "A+  a", "A+ \n",
        "A+ \x7f", "\t+", "A+ \xc3", "\xc3+", "\xc3\xa9\xc3\xa9+", "A+ \xc2\x80", "A++", "K7K7+",
        "A+scaw 7890123456",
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
    CHECK(stream_write(writer, "A+\0a", 4, NULL, 0) == ERROR_BAD_REQUEST);
    CHECK(write_text(writer, "A+wacs a") == OK); /* any order, and it comes in ours */
    READS(s, "A+scaw a|");

    /* It changes nothing for the keyboards. */
    CHECK(write_text(writer, "LS+s") == OK && write_text(writer, "CL+") == OK);
    hit(&left, A);
    READS(s, "LS+s|CL+|A+ a|A- a|");

    /* The last one that closes lets go of all. */
    Stream *other = open_to(OPEN_WRITE);
    CHECK(stream_close(writer) == OK);
    NOTHING_ELSE(s);
    CHECK(stream_close(other) == OK);
    READS(s, "CL-|LS-|A- a|");

    writer = open_to(OPEN_WRITE);
    for (int i = 0; i < EVENTS_WRITTEN; i++)
        CHECK(write_text(writer, "A+ a") == OK);
    CHECK(write_text(writer, "B+ b") == ERROR_BAD_REQUEST);
    CHECK(write_text(writer, "A* a") == OK && write_text(writer, "A- a") == OK);
    CHECK(write_text(writer, "B+ b") == OK);
    CHECK(stream_close(writer) == OK && stream_close(s) == OK);
}

/* ---- Keyboards that come and go ---- */

static Device *borrowed;
static void borrow_added(Device *d) { borrowed = d; }
static void borrow_removed(Device *d, bool restarting) { (void)d, (void)restarting; }
static void borrow_key(Device *d, uint16_t key, bool pressed) { (void)d, (void)key, (void)pressed; }

static void test_leaving(void)
{
    static KeyboardEvents borrower = { { "keyboard", borrow_added, borrow_removed }, borrow_key };
    Stream *s = open_to(OPEN_READ);

    plug(&third, &simple_driver, "third");
    CHECK(value_of("keyboards") == 3);
    down(&third, SHIFT);
    down(&left, A);
    down(&third, B);
    settle();
    READS(s, "LS+s|A+s A|B+s B|");
    device_remove(third.device);
    READS(s, "B-s B|LS-|");
    CHECK(value_of("keyboards") == 2);
    up(&left, A);
    READS(s, "A- A|");

    hit(&left, CAPS);
    down(&left, A);
    READS(s, "CL+|CL-|A+ A|");
    devices_borrow(&borrower.common);
    READS(s, "A- A|");
    CHECK(borrowed && value_of("keyboards") == 0);
    down(&left, B); /* it goes to the borrower */
    devices_return(&borrower.common);
    CHECK(value_of("keyboards") == 2);
    up(&left, B);
    hit(&left, A);
    hit(&left, CAPS);
    READS(s, "A+ A|A- A|CL+|CL-|"); /* the locks stay */
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

static void check_lights(int line, unsigned lights)
{
    WAIT_SOON(atomic_load(&left.lights) == lights && atomic_load(&right.lights) == lights);
    test_check(atomic_load(&left.lights) == lights && atomic_load(&right.lights) == lights, __FILE__,
               line, "the lights");
}
#define LIGHTS(lights) check_lights(__LINE__, lights)

static void test_lights(void)
{
    LIGHTS(LIGHT_NUM_LOCK);
    hit(&left, CAPS);
    LIGHTS(LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK);
    plug(&third, &simple_driver, "third"); /* one without lights changes nothing */
    hit(&third, SCROLL);
    LIGHTS(LIGHT_NUM_LOCK | LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK);
    device_remove(third.device);
    hit(&right, NUM);
    LIGHTS(LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK);
    settle(); /* a new one gets them too */
    CHECK(atomic_load(&newest.lights) == (LIGHT_CAPS_LOCK | LIGHT_SCROLL_LOCK));
    hit(&left, CAPS);
    hit(&left, SCROLL);
    hit(&left, NUM);
    LIGHTS(LIGHT_NUM_LOCK);
}

/* ---- Repeats, with a clock of the test ---- */

static Lock own_lock;
static Events own_events;
static Typing typing;
static KeySettings settings = { .repeat_delay = 500, .repeat_rate = 20 };
#define MS UINT64_C(1000)
#define KEY(key, pressed, ms) typing_moved(&typing, &settings, &left, key, pressed, (ms) * MS)
#define REPEAT(ms) typing_repeat(&typing, &settings, (ms) * MS)
#define WAIT(ms) typing_wait_ms(&typing, (ms) * MS)
#define NOTHING(s) CHECK(read_now(s) == ERROR_TIME_LIMIT)

/* Holds A from the time 0, and reads that. */
static void hold(Stream *s)
{
    KEY(A, true, 0);
    READS(s, "A+ a|");
    CHECK(WAIT(0) == 500);
}

static void test_repeats(void)
{
    Stream *s;

    lock_init(&own_lock);
    events_init(&own_events, "test", message_read_key, &own_lock, NULL);
    typing_init(&typing, &own_events);
    settings.layout = layout_find("us-intl");
    CHECK(resolver_add("test", events_open, &own_events) != NULL);
    CHECK(stream_open("/dev/test/events", OPEN_READ, &s, 0) == OK);

    CHECK(WAIT(0) == FOREVER);
    hold(s);
    REPEAT(499);
    NOTHING(s);
    CHECK(WAIT(499) == 1);
    REPEAT(500);
    READS(s, "A* a|");
    CHECK(WAIT(500) == 50);
    REPEAT(540);
    NOTHING(s);
    REPEAT(560); /* a little late: the next one is on time */
    CHECK(WAIT(560) == 40);
    REPEAT(601); /* the reader didn't take the last one yet */
    READS(s, "A* a|");
    NOTHING(s);
    REPEAT(1000); /* very late: not made up for */
    READS(s, "A* a|");
    CHECK(WAIT(1000) == 50);
    KEY(A, false, 1010);
    READS(s, "A- a|");
    CHECK(WAIT(1010) == FOREVER);

    /* Each reason to stop. */
    hold(s);
    KEY(B, true, 100);
    READS(s, "B+ b|");
    CHECK(WAIT(100) == 500);
    KEY(A, false, 200); /* that one doesn't matter any more */
    CHECK(WAIT(200) == 400);
    KEY(SHIFT, true, 300);
    CHECK(WAIT(300) == FOREVER);
    KEY(ENTER, true, 400);
    CHECK(WAIT(400) == 500);
    READS(s, "A- a|LS+s|EN+s|");
    REPEAT(900);
    READS(s, "EN*s|");
    KEY(SHIFT, false, 900);
    CHECK(WAIT(900) == FOREVER);
    typing_gone(&typing, &settings, &left);
    READS(s, "LS-|EN-|B- b|");
    hold(s);
    typing_gone(&typing, &settings, NULL);
    READS(s, "A- a|");
    CHECK(WAIT(0) == FOREVER);

    /* Those that never do. */
    static const uint16_t never[] = { SHIFT, RIGHT_ALT, CAPS, NUM, SCROLL, QUOTE };
    for (size_t i = 0; i < sizeof never / sizeof never[0]; i++) {
        KEY(never[i], true, 0);
        CHECK(WAIT(0) == FOREVER);
        KEY(never[i], false, 0);
        KEY(never[i], true, 0); /* the locks as they were */
        KEY(never[i], false, 0);
    }
    while (read_now(s) == OK)
        ;

    settings.repeat_rate = 0;
    KEY(B, true, 0);
    CHECK(WAIT(0) == FOREVER);
    KEY(B, false, 0);
    settings.repeat_rate = 20;
    KEY(B, true, 0);
    settings.repeat_rate = 0; /* also while it is held */
    REPEAT(500);
    CHECK(WAIT(500) == FOREVER);
    KEY(B, false, 500);
    settings.repeat_rate = 20;
    READS(s, "B+ b|B- b|B+ b|B- b|");
    NOTHING(s);

    /* A new reader didn't see the press. */
    hold(s);
    CHECK(stream_close(s) == OK);
    CHECK(stream_open("/dev/test/events", OPEN_READ, &s, 0) == OK);
    REPEAT(500);
    NOTHING(s);
    CHECK(WAIT(500) == FOREVER);
    KEY(A, false, 600);
    NOTHING(s);
    CHECK(stream_close(s) == OK);
}

/* The same with the thread and the real clock. */
static void test_real_repeats(void)
{
    Stream *s = open_to(OPEN_READ);

    CHECK(set("repeat_rate", "61") == ERROR_BAD_REQUEST && set("repeat_delay", "99") == ERROR_BAD_REQUEST);
    CHECK(set("repeat_delay", "100") == OK && set("repeat_rate", "60") == OK);
    uint64_t start_us = time_now_us();
    down(&left, A);
    READS(s, "A+ a|A* a|A* a|A* a|");
    CHECK(time_now_us() - start_us >= 130000);
    CHECK(set("repeat_rate", "0") == OK);
    up(&left, A);
    settle();
    while (read_now(s) == OK)
        ;
    NOTHING_ELSE(s);
    CHECK(stream_close(s) == OK);
}

/* ---- Threads ---- */

#define ROUNDS 1000
static atomic_int busy;
static atomic_bool enough;

static void run_device(void *arg)
{
    (void)arg;
    for (unsigned i = 0; !atomic_load(&enough); i++) {
        hit(&left, A);
        down(&right, SHIFT);
        hit(&right, A);
        up(&right, SHIFT);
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

        for (int i = 0; i < 20; i++) {
            CHECK(stream_write(writer, "Z+ z", 4, NULL, SOON_MS) == OK);
            if (i % 4 != 0) /* or else the close does it */
                CHECK(stream_write(writer, "Z- z", 4, NULL, SOON_MS) == OK);
        }
        CHECK(stream_close(writer) == OK);
        thread_sleep(1);
    }
    atomic_fetch_sub(&busy, 1);
}

/* No reader sees the release of what it didn't see pressed, and after a loss all is released first. */
static void read_some(Stream *s, int count)
{
    int held[128] = { 0 }, all_held = 0;
    bool releasing = false;

    for (int i = 0; i < count; i++) {
        char text[MESSAGE_SIZE] = "";
        size_t size = 0;
        Error e = stream_read(s, text, sizeof text, &size, SOON_MS);

        if (e == ERROR_STREAM_LOST) {
            releasing = true;
            continue;
        }
        const char *sign = memchr(text, '+', size);
        bool pressed = sign != NULL;
        releasing &= all_held > 0;
        /* The first letter is enough to tell these apart. */
        int *key = &held[(unsigned char)text[0] % 128];
        CHECK(e == OK && (pressed || *key > 0) && !(releasing && pressed));
        *key += pressed ? 1 : -1;
        all_held += pressed ? 1 : -1;
    }
}

static void test_threads(void)
{
    atomic_store(&busy, 2);
    CHECK(thread_create("device", run_device, NULL, STACK, PRIORITY_NORMAL));
    CHECK(thread_create("writer", run_writer, NULL, STACK, PRIORITY_NORMAL));
    for (int i = 0; i < ROUNDS; i++) {
        Stream *s = open_to(OPEN_READ);

        read_some(s, i % 100 == 0 ? 500 : i % 7);
        CHECK(stream_close(s) == OK);
    }
    atomic_store(&enough, true);
    WAIT_SOON(atomic_load(&busy) == 0);
    CHECK(atomic_load(&busy) == 0);
    settle();
    test_messages(); /* nothing is held */
}

void kernel_main(void)
{
    static Driver *const drivers[] = { &driver.common, &simple_driver.common, NULL };

    resolver_init();
    input_module_init();
    drivers_start(drivers);
    plug(&left, &driver, "left");
    plug(&right, &driver, "right");
    CHECK(set("repeat_rate", "0") == OK); /* a busy PC may take long between a press and its release */
    test_messages();
    test_two_keyboards();
    test_layouts();
    test_many_held();
    test_opening();
    test_no_reader();
    test_losing();
    test_full_for_writer();
    test_writing();
    test_leaving();
    test_lights();
    test_repeats();
    test_real_repeats();
    test_threads();
    drivers_stop();
    test_end();
}

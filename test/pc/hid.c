/* platform/shared: from the reports of keyboards and mice to events. */
#include <stdarg.h>
#include <sys/mman.h>
#include <unistd.h>

#include "hid-keyboard.h"
#include "hid-mouse.h"
#include "test.h"

/* ---- A fake driver and module of each type, which write down the events ---- */

static char events[2000];
static bool quiet; /* the random test: only checks */
static bool key_held[256], button_held[33];

__attribute__((format(printf, 1, 2))) static void note(const char *format, ...)
{
    size_t used = strlen(events);
    va_list arguments;

    if (quiet)
        return;
    va_start(arguments, format);
    vsnprintf(events + used, sizeof events - used, format, arguments);
    va_end(arguments);
}

static void key_event(Device *d, uint16_t key, bool pressed)
{
    (void)d;
    CHECK(key >= 4 && key < 256 && key_held[key % 256] != pressed);
    key_held[key % 256] = pressed;
    note("%c%02X ", pressed ? '+' : '-', key);
}

static void move_event(Device *d, int x, int y)
{
    (void)d;
    CHECK(x || y);
    note("move %d %d ", x, y);
}

static void button_event(Device *d, unsigned button, bool pressed)
{
    (void)d;
    CHECK(button >= 1 && button <= 32 && button_held[button % 33] != pressed);
    button_held[button % 33] = pressed;
    note("%cbutton %u ", pressed ? '+' : '-', button);
}

static void wheel_event(Device *d, int steps)
{
    (void)d;
    CHECK(steps);
    note("wheel %d ", steps);
}

static KeyboardDriver keyboard_driver = {
    .common = { .part = { .name = "keyboard" }, .type = "keyboard" },
};
static MouseDriver mouse_driver = {
    .common = { .part = { .name = "mouse" }, .type = "mouse" },
};
static KeyboardEvents keyboard_events = {
    .common = { .type = "keyboard" },
    .key_event = key_event,
};
static MouseEvents mouse_events = {
    .common = { .type = "mouse" },
    .move_event = move_event,
    .button_event = button_event,
    .wheel_event = wheel_event,
};
static Device keyboard_device = { .driver = &keyboard_driver.common, .name = "keyboard" };
static Device mouse_device = { .driver = &mouse_driver.common, .name = "mouse" };

/* ---- Helpers ---- */

/* A page that can't be touched follows this one, so that reading past the end is a crash. */
static uint8_t *page_end;

static void make_pages(void)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    uint8_t *pages =
        mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (pages == MAP_FAILED || mprotect(pages + page, page, PROT_NONE) != 0) {
        test_print("no memory for the pages\n");
        test_exit(false);
    }
    page_end = pages + page;
}

/* A copy that ends where the page does. */
static const uint8_t *at_end(const uint8_t *bytes, size_t length)
{
    return length ? memcpy(page_end - length, bytes, length) : page_end;
}

static void check_events(int line, const char *expected)
{
    if (strcmp(events, expected) != 0) {
        char text[4200];

        snprintf(text, sizeof text, "expected: %s\nfound:    %s\n", expected, events);
        test_print(text);
        test_check(false, __FILE__, line, "events");
    }
    events[0] = '\0';
}

#define BYTES(...) (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })

static void send_keyboard(int line, HidKeyboard *k, const char *expected, const uint8_t *report,
                          size_t length)
{
    hid_keyboard_report(k, &keyboard_device, at_end(report, length), length);
    check_events(line, expected);
}

static void send_mouse(int line, HidMouse *m, const char *expected, const uint8_t *report,
                       size_t length)
{
    hid_mouse_report(m, &mouse_device, at_end(report, length), length);
    check_events(line, expected);
}

/* Sends a report and checks the events it gives. */
#define KEYS(k, expected, ...) send_keyboard(__LINE__, k, expected, BYTES(__VA_ARGS__))
#define MOUSE(m, expected, ...) send_mouse(__LINE__, m, expected, BYTES(__VA_ARGS__))

static bool keyboard_layout(HidKeyboard *k, const uint8_t *map, size_t length)
{
    return hid_keyboard_find_layout(k, at_end(map, length), length);
}

static bool mouse_layout(HidMouse *m, const uint8_t *map, size_t length)
{
    return hid_mouse_find_layout(m, at_end(map, length), length);
}

/* ---- Descriptions ---- */

/* The examples of the HID 1.11 standard, appendix E.6 and E.10. */
#define MODIFIERS 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, \
                  0x95, 0x08, 0x81, 0x02
#define RESERVED_BYTE 0x95, 0x01, 0x75, 0x08, 0x81, 0x01
#define LIGHTS 0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, \
               0x95, 0x01, 0x75, 0x03, 0x91, 0x01
#define SIX_KEYS 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, \
                 0x29, 0x65, 0x81, 0x00
#define KEYBOARD_BEGIN 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01
#define BOOT_KEYBOARD KEYBOARD_BEGIN, MODIFIERS, RESERVED_BYTE, LIGHTS, SIX_KEYS, 0xC0

#define MOUSE_BEGIN 0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00
#define THREE_BUTTONS 0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, \
                      0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01
#define XY_8 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, \
             0x95, 0x02, 0x81, 0x06
#define END_MOUSE 0xC0, 0xC0
#define BOOT_MOUSE MOUSE_BEGIN, THREE_BUTTONS, XY_8, END_MOUSE

/* Read from an HP USB Optical Mouse (03f0:094a). It says that 8 bits are its 3 buttons. */
#define HP_MOUSE 0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01, \
                 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x08, 0x75, 0x01, 0x81, 0x02, 0x05, 0x01, \
                 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, \
                 0x81, 0x06, 0xC0, 0xC0

/* By hand. */
#define MEDIA_KEYS(id) 0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, id, 0x19, 0x00, 0x2A, 0x3C, 0x02, \
                       0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xC0
#define FIVE_BUTTONS 0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x95, 0x05, 0x75, 0x01, 0x81, 0x02, \
                     0x95, 0x01, 0x75, 0x03, 0x81, 0x01
#define XY(bits) 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x75, bits, 0x95, 0x02, 0x81, 0x06
#define WHEEL 0x09, 0x38, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06

/* ---- Keyboard ---- */

static void test_keyboard_reports(void)
{
    HidKeyboard k = { 0 };

    /* No layout yet. */
    KEYS(&k, "", 0xFF, 0, 4, 0, 0, 0, 0, 0);
    send_keyboard(__LINE__, &k, "", NULL, 0);

    hid_keyboard_boot(&k);
    KEYS(&k, "+04 ", 0, 0, 4, 0, 0, 0, 0, 0);
    KEYS(&k, "", 0, 0, 4, 0, 0, 0, 0, 0);
    KEYS(&k, "-04 ", 0, 0, 0, 0, 0, 0, 0, 0);

    /* Three, released in another order. */
    KEYS(&k, "+04 +05 +06 ", 0, 0, 4, 5, 6, 0, 0, 0);
    KEYS(&k, "-05 ", 0, 0, 4, 6, 0, 0, 0, 0);
    KEYS(&k, "-04 ", 0, 0, 6, 0, 0, 0, 0, 0);
    KEYS(&k, "-06 ", 0, 0, 0, 0, 0, 0, 0, 0);

    for (unsigned i = 0; i < 8; i++) {
        char pressed[8], released[8];

        snprintf(pressed, sizeof pressed, "+%02X ", 0xE0 + i);
        snprintf(released, sizeof released, "-%02X ", 0xE0 + i);
        KEYS(&k, pressed, (uint8_t)(1 << i), 0, 0, 0, 0, 0, 0, 0);
        KEYS(&k, released, 0, 0, 0, 0, 0, 0, 0, 0);
    }

    /* The modifier comes before the key it changes, and the release before both. */
    KEYS(&k, "+04 ", 0, 0, 4, 0, 0, 0, 0, 0);
    KEYS(&k, "-04 +E1 +05 ", 2, 0, 5, 0, 0, 0, 0, 0);
    KEYS(&k, "-E1 -05 ", 0, 0, 0, 0, 0, 0, 0, 0);

    /* Recorded from a Logitech keyboard on the Nano: Shift, and then A. */
    KEYS(&k, "+E1 ", 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
    KEYS(&k, "+04 ", 0x02, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00);
    KEYS(&k, "-04 ", 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
    KEYS(&k, "-E1 ", 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00);

    /* What says nothing about the keys. */
    KEYS(&k, "+04 +05 ", 0, 0, 4, 5, 0, 0, 0, 0);
    send_keyboard(__LINE__, &k, "", NULL, 0);
    KEYS(&k, "", 0);
    KEYS(&k, "", 0, 0, 0, 0, 0, 0, 0);
    KEYS(&k, "", 0, 0, 1, 1, 1, 1, 1, 1);
    KEYS(&k, "", 2, 0, 4, 5, 6, 3, 0, 0);
    KEYS(&k, "-05 +06 ", 0, 0, 4, 6, 0, 0, 0, 0);
    KEYS(&k, "-04 -06 ", 0, 0, 0, 0, 0, 0, 0, 0);

    /* The same key twice. */
    KEYS(&k, "+E0 +04 ", 1, 0, 4, 4, 0xE0, 0, 0, 0);
    KEYS(&k, "-E0 -04 ", 0, 0, 0, 0, 0, 0, 0, 0);
}

static void test_keyboard_layouts(void)
{
    HidKeyboard k;

    CHECK(keyboard_layout(&k, BYTES(BOOT_KEYBOARD)));
    CHECK(k.report_id == 0 && k.first_key == 2 && k.key_count == 6);
    KEYS(&k, "+E1 +04 ", 2, 0, 4, 0, 0, 0, 0, 0);

    /* Nothing stays held from before. */
    CHECK(keyboard_layout(&k, BYTES(MEDIA_KEYS(1), KEYBOARD_BEGIN, 0x85, 2, MODIFIERS,
                                    RESERVED_BYTE, LIGHTS, SIX_KEYS, 0xC0)));
    CHECK(k.report_id == 2 && k.first_key == 2 && k.key_count == 6);
    memset(key_held, 0, sizeof key_held);
    KEYS(&k, "", 0, 0, 0, 0, 0, 0, 0, 0);

    /* Without the reserved byte. */
    CHECK(keyboard_layout(&k, BYTES(KEYBOARD_BEGIN, MODIFIERS, SIX_KEYS, 0xC0)));
    CHECK(k.report_id == 0 && k.first_key == 1 && k.key_count == 6);
    KEYS(&k, "+04 ", 0, 4, 0, 0, 0, 0, 0);
    KEYS(&k, "-04 ", 0, 0, 0, 0, 0, 0, 0);

    CHECK(!keyboard_layout(&k, BYTES(BOOT_MOUSE)));
    CHECK(!keyboard_layout(&k, BYTES(MEDIA_KEYS(1))));
    CHECK(!keyboard_layout(&k, NULL, 0));
    KEYS(&k, "", 0xFF, 0, 4, 0, 0, 0, 0, 0);

    /* 2^29 fields of 8 bits, which in 32 bits would leave the keys at the byte 1. */
    CHECK(!keyboard_layout(&k, BYTES(KEYBOARD_BEGIN, MODIFIERS, 0x75, 0x08, 0x97, 0, 0, 0, 0x20,
                                     0x81, 0x01, SIX_KEYS, 0xC0)));
}

/* ---- Mouse ---- */

static void test_mouse_reports(void)
{
    HidMouse m = { 0 };

    MOUSE(&m, "", 1, 1, 1); /* no layout yet */

    CHECK(mouse_layout(&m, BYTES(BOOT_MOUSE)));
    CHECK(m.report_id == 0 && m.buttons.bits == 3 && m.wheel.bits == 0);
    MOUSE(&m, "", 0, 0, 0);
    MOUSE(&m, "move 5 -3 ", 0, 5, 0xFD);
    MOUSE(&m, "move 127 -128 ", 0, 0x7F, 0x80);
    MOUSE(&m, "move 1 0 +button 1 ", 1, 1, 0);
    MOUSE(&m, "", 1, 0, 0);
    MOUSE(&m, "-button 1 +button 2 +button 3 ", 6, 0, 0);
    /* Too short: the buttons don't change either. */
    send_mouse(__LINE__, &m, "", NULL, 0);
    MOUSE(&m, "", 0, 1);
    MOUSE(&m, "-button 2 -button 3 ", 0, 0, 0);
    /* The bits that fill the first byte are no buttons. */
    MOUSE(&m, "", 0xF8, 0, 0);

    /* 12 bits, with a report number and a wheel. */
    CHECK(mouse_layout(&m, BYTES(MOUSE_BEGIN, 0x85, 3, FIVE_BUTTONS, XY(12), WHEEL, END_MOUSE)));
    CHECK(m.report_id == 3 && m.buttons.bits == 5 && m.x.bits == 12 && m.wheel.bits == 8);
    MOUSE(&m, "move 2047 -2048 ", 3, 0, 0xFF, 0x07, 0x80, 0);
    MOUSE(&m, "move -1 1 ", 3, 0, 0xFF, 0x1F, 0x00, 0);
    MOUSE(&m, "move 1 0 +button 4 +button 5 wheel 1 ", 3, 0x18, 1, 0, 0, 1);
    MOUSE(&m, "-button 4 -button 5 wheel -1 ", 3, 0, 0, 0, 0, 0xFF);
    MOUSE(&m, "wheel -128 ", 3, 0, 0, 0, 0, 0x80);
    MOUSE(&m, "", 2, 0x1F, 1, 1, 1, 1);
    MOUSE(&m, "", 3, 0x1F, 1, 1, 1);
    MOUSE(&m, "", 3);

    for (unsigned i = 0; i < 5; i++) {
        char pressed[20], released[20];

        snprintf(pressed, sizeof pressed, "+button %u ", i + 1);
        snprintf(released, sizeof released, "-button %u ", i + 1);
        MOUSE(&m, pressed, 3, (uint8_t)(1 << i), 0, 0, 0, 0);
        MOUSE(&m, released, 3, 0, 0, 0, 0, 0);
    }

    CHECK(mouse_layout(&m, BYTES(MOUSE_BEGIN, FIVE_BUTTONS, XY(16), WHEEL, END_MOUSE)));
    MOUSE(&m, "move 32767 -32768 ", 0, 0xFF, 0x7F, 0x00, 0x80, 0);
    MOUSE(&m, "move -2 256 ", 0, 0xFE, 0xFF, 0x00, 0x01, 0);

    CHECK(mouse_layout(&m, BYTES(HP_MOUSE)));
    CHECK(m.report_id == 0 && m.buttons.bit == 0 && m.x.bit == 8 && m.y.bit == 16 &&
          m.wheel.bit == 24 && m.wheel.bits == 8);
    MOUSE(&m, "move 5 -3 +button 1 wheel -1 ", 1, 5, 0xFD, 0xFF);
    MOUSE(&m, "-button 1 +button 3 ", 4, 0, 0, 0);
    MOUSE(&m, "-button 3 ", 0, 0, 0, 0);
    /* Recorded from it on the Nano: moved fast, a button, the wheel. */
    MOUSE(&m, "move -40 127 ", 0x00, 0xD8, 0x7F, 0x00);
    MOUSE(&m, "+button 2 ", 0x02, 0x00, 0x00, 0x00);
    MOUSE(&m, "-button 2 ", 0x00, 0x00, 0x00, 0x00);
    MOUSE(&m, "wheel 1 ", 0x00, 0x00, 0x00, 0x01);
    MOUSE(&m, "wheel -1 ", 0x00, 0x00, 0x00, 0xFF);
}

static void test_mouse_layouts(void)
{
    HidMouse m;

    /* A keyboard's report first. */
    CHECK(mouse_layout(&m, BYTES(KEYBOARD_BEGIN, 0x85, 1, MODIFIERS, RESERVED_BYTE, SIX_KEYS, 0xC0,
                                 MOUSE_BEGIN, 0x85, 2, THREE_BUTTONS, XY_8, END_MOUSE,
                                 MEDIA_KEYS(3))));
    CHECK(m.report_id == 2 && m.buttons.bit == 8 && m.x.bit == 16 && m.y.bit == 24);

    /* Usages that name their own page, in 4 bytes. */
    CHECK(mouse_layout(&m, BYTES(0x0B, 0x30, 0, 1, 0, 0x0B, 0x31, 0, 1, 0, 0x75, 8, 0x95, 2, 0x81,
                                 0x06)));

    /* Absolute, as a touch screen. */
    CHECK(!mouse_layout(&m, BYTES(MOUSE_BEGIN, THREE_BUTTONS, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
                                  0x75, 0x10, 0x95, 0x02, 0x81, 0x02, END_MOUSE)));
    MOUSE(&m, "", 1, 1, 1, 1, 1);

    CHECK(!mouse_layout(&m, BYTES(BOOT_KEYBOARD)));
    CHECK(!mouse_layout(&m, NULL, 0));
    CHECK(!mouse_layout(&m, BYTES(0xA4, BOOT_MOUSE))); /* Push */
    CHECK(!mouse_layout(&m, BYTES(BOOT_MOUSE, 0xFE, 0, 0))); /* a long item */

    /* An item cut at the end, with each length of value. */
    CHECK(!mouse_layout(&m, BYTES(BOOT_MOUSE, 0x05)));
    CHECK(!mouse_layout(&m, BYTES(BOOT_MOUSE, 0x06, 0)));
    CHECK(!mouse_layout(&m, BYTES(BOOT_MOUSE, 0x07, 0, 0, 0)));
    MOUSE(&m, "", 1, 1, 1);

    /* The last place where the movement fits in 64 bytes, and one bit further. */
    CHECK(mouse_layout(&m, BYTES(0x75, 1, 0x96, 0xF0, 0x01, 0x81, 0x01, XY(8))));
    CHECK(m.x.bit == 496 && m.y.bit == 504);
    CHECK(!mouse_layout(&m, BYTES(0x75, 1, 0x96, 0xF1, 0x01, 0x81, 0x01, XY(8))));

    /* Sizes and counts that would come back to the beginning in 16 or 32 bits. */
    CHECK(!mouse_layout(&m, BYTES(0x75, 8, 0x96, 0x00, 0x20, 0x81, 0x01, XY(8))));
    CHECK(!mouse_layout(&m, BYTES(0x75, 8, 0x97, 0, 0, 0, 0x20, 0x81, 0x01, XY(8))));
    CHECK(!mouse_layout(&m, BYTES(0x77, 0, 0, 0, 0x80, 0x95, 2, 0x81, 0x01, XY(8))));
    CHECK(!mouse_layout(&m, BYTES(0x77, 0xFF, 0xFF, 0xFF, 0xFF, 0x97, 0xFF, 0xFF, 0xFF, 0xFF, 0x81,
                                  0x01, XY(8))));
    CHECK(!mouse_layout(&m, BYTES(XY(33))));
    /* 4 billion values of the movement's own field must not take long. */
    CHECK(mouse_layout(&m, BYTES(0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x75, 1, 0x97, 0xFF, 0xFF,
                                 0xFF, 0xFF, 0x81, 0x06)));
}

/* ---- Random descriptions and reports ---- */

enum { RANDOM_ROUNDS = 100000, MAP_MAX = 160 };

static uint32_t random_state = 57;

static uint32_t random_below(uint32_t limit)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state % limit;
}

/* Bytes, items that mean something, or a good description with some bytes changed: only the last
 * two get far. */
static size_t random_map(uint8_t map[MAP_MAX])
{
    static const uint8_t kinds[] = { 0x04, 0x08, 0x18, 0x74, 0x80, 0x84, 0x94, 0xA0, 0xC0 };
    static const uint8_t values[] = { 0, 1, 2, 3, 6, 7, 8, 9, 12, 16, 0x30, 0x31, 0x38, 0xE0 };
    static const uint8_t good[] = { BOOT_KEYBOARD, MOUSE_BEGIN, 0x85, 2, FIVE_BUTTONS, XY(12),
                                    WHEEL, END_MOUSE };
    const size_t length = random_below(MAP_MAX + 1);

    switch (random_below(3)) {
    case 0:
        for (size_t i = 0; i < length; i++)
            map[i] = (uint8_t)random_below(256);
        return length;
    case 1:
        for (size_t i = 0; i < length; i++)
            map[i] = i % 2 == 0 ? kinds[random_below(sizeof kinds)] | 1
                                : values[random_below(sizeof values)];
        return length;
    default:
        memcpy(map, good, sizeof good);
        for (uint32_t i = random_below(4); i > 0; i--)
            map[random_below(sizeof good)] = (uint8_t)random_below(256);
        return sizeof good;
    }
}

static void test_random(void)
{
    unsigned keyboards = 0, mice = 0;

    _Static_assert(sizeof((const uint8_t[]){ BOOT_KEYBOARD, MOUSE_BEGIN, 0x85, 2, FIVE_BUTTONS,
                                             XY(12), WHEEL, END_MOUSE }) <= MAP_MAX, "MAP_MAX");
    quiet = true;
    for (int round = 0; round < RANDOM_ROUNDS; round++) {
        uint8_t map[MAP_MAX], report[80];
        const size_t length = random_map(map);
        HidKeyboard k;
        HidMouse m;

        keyboards += keyboard_layout(&k, map, length);
        mice += mouse_layout(&m, map, length);
        memset(key_held, 0, sizeof key_held);
        memset(button_held, 0, sizeof button_held);
        for (int i = 0; i < 4; i++) {
            const size_t size = random_below(sizeof report + 1);

            for (size_t j = 0; j < size; j++)
                report[j] = (uint8_t)random_below(256);
            hid_keyboard_report(&k, &keyboard_device, at_end(report, size), size);
            if (size > 0 && m.report_id)
                report[0] = m.report_id;
            hid_mouse_report(&m, &mouse_device, at_end(report, size), size);
        }
    }
    quiet = false;
    /* Or the reports would have tried nothing. */
    CHECK(keyboards > 1000 && mice > 1000);
}

void kernel_main(void)
{
    make_pages();
    events_register(&keyboard_events.common);
    events_register(&mouse_events.common);
    test_keyboard_reports();
    test_keyboard_layouts();
    test_mouse_reports();
    test_mouse_layouts();
    test_random();
    test_end();
}

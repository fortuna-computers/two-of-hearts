/* base2h, keyboard and mouse, by a program that uses the library: test/kernel/library-base2h.c starts it. The first
 * argument is a letter that says which. It writes the messages itself, in a second stream. Returns 0, or the line of
 * the first thing that wasn't as it should, which it also logs. */
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define KEYS "/dev/keyboard/events"
#define MICE "/dev/mouse/events"
#define SOON_MS 2000

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static B2hKeyboard *keyboard;
static B2hMouse *mouse;
static Stream *typist, *hand;
static B2hKeyEvent key;
static B2hMouseEvent moved;

static bool write_text(Stream *to, const char *text)
{
    return res2h_stream_write(to, text, strlen(text), NULL, SOON_MS) == OK;
}

/* Writes one message, and reads what it becomes. */
static bool typed(const char *text, int code, B2hKeyAction action, unsigned held, uint32_t character)
{
    return write_text(typist, text) && b2h_keyboard_read(keyboard, &key, SOON_MS) == OK && key.key == code &&
           key.action == action && key.held == held && key.character == character;
}

static bool done(const char *text, B2hMouseAction action, int x, int y, int button, int wheel)
{
    return write_text(hand, text) && b2h_mouse_read(mouse, &moved, SOON_MS) == OK && moved.action == action &&
           moved.x == x && moved.y == y && moved.button == button && moved.wheel == wheel;
}

/* The kernel's table "Names of the keys". */
static const struct {
    const char *name;
    int key;
} table[] = {
#define K(name, key) { name, B2H_KEY_##key }
    K("EN", ENTER), K("ES", ESCAPE), K("BS", BACKSPACE), K("TB", TAB), K("SP", SPACE), K("CL", CAPS_LOCK),
    K("SL", SCROLL_LOCK), K("NL", NUM_LOCK), K("F1", F1), K("F2", F2), K("F3", F3), K("F4", F4), K("F5", F5),
    K("F6", F6), K("F7", F7), K("F8", F8), K("F9", F9), K("F10", F10), K("F11", F11), K("F12", F12), K("F13", F13),
    K("F14", F14), K("F15", F15), K("F16", F16), K("F17", F17), K("F18", F18), K("F19", F19), K("F20", F20),
    K("F21", F21), K("F22", F22), K("F23", F23), K("F24", F24), K("PS", PRINT_SCREEN), K("PB", PAUSE),
    K("IN", INSERT), K("HM", HOME), K("ED", END), K("PU", PAGE_UP), K("PD", PAGE_DOWN), K("DL", DELETE),
    K("LT", LEFT), K("RT", RIGHT), K("UP", UP), K("DN", DOWN), K("MN", MENU), K("LC", LEFT_CTRL),
    K("LS", LEFT_SHIFT), K("LA", LEFT_ALT), K("LW", LEFT_WINDOWS), K("RC", RIGHT_CTRL), K("RS", RIGHT_SHIFT),
    K("RA", RIGHT_ALT), K("RW", RIGHT_WINDOWS), K("K0", PAD_0), K("K1", PAD_1), K("K2", PAD_2), K("K3", PAD_3),
    K("K4", PAD_4), K("K5", PAD_5), K("K6", PAD_6), K("K7", PAD_7), K("K8", PAD_8), K("K9", PAD_9),
    K("K.", PAD_POINT), K("KD", PAD_DIVIDE), K("KX", PAD_MULTIPLY), K("KM", PAD_MINUS), K("KP", PAD_PLUS),
    K("KE", PAD_ENTER), K("K=", PAD_EQUALS), K("K,", PAD_COMMA),
#undef K
};
#define TABLE (sizeof table / sizeof table[0])

/* names: all those of the kernel, with a space after each. */
static int all_names(const char *names)
{
    bool seen[TABLE] = { false };

    while (*names) {
        char text[8] = { 0 };
        size_t size = strcspn(names, " "), i = 0;

        NEED(size == 2 || size == 3);
        while (i < TABLE && (strlen(table[i].name) != size || memcmp(table[i].name, names, size) != 0))
            i++;
        NEED(i < TABLE && table[i].key == B2H_KEY_ENTER + (int)i);
        seen[i] = true;
        memcpy(text, names, size);
        text[size] = '+';
        NEED(typed(text, table[i].key, B2H_PRESSED, 0, 0));
        text[size] = '-';
        NEED(typed(text, table[i].key, B2H_RELEASED, 0, 0));
        names += size + 1;
    }
    for (size_t i = 0; i < TABLE; i++)
        NEED(seen[i]);
    return 0;
}

static int keys(const char *names)
{
    B2hKeyboard *second = (B2hKeyboard *)1;

    NEED(b2h_keyboard_open(&keyboard) == OK && res2h_stream_open(KEYS, OPEN_WRITE, &typist, 0) == OK);
    NEED(b2h_keyboard_open(&second) == ERROR_IN_USE && !second);
    NEED(b2h_keyboard_read(keyboard, &key, 0) == ERROR_TIME_LIMIT);
    NEED(b2h_keyboard_read(keyboard, &key, 20) == ERROR_TIME_LIMIT);
    NEED(all_names(names) == 0);

    /* Characters of 1 to 4 bytes, and the keys that are signs. */
    NEED(typed("A+ a", 'A', B2H_PRESSED, 0, 'a') && typed("A* a", 'A', B2H_REPEATED, 0, 'a'));
    NEED(typed("A- a", 'A', B2H_RELEASED, 0, 'a'));
    NEED(typed("É+ é", 0xc9, B2H_PRESSED, 0, 0xe9) && typed("É- é", 0xc9, B2H_RELEASED, 0, 0xe9));
    NEED(typed("€+ €", 0x20ac, B2H_PRESSED, 0, 0x20ac) && typed("€- €", 0x20ac, B2H_RELEASED, 0, 0x20ac));
    NEED(typed("😀+ 😀", 0x1f600, B2H_PRESSED, 0, 0x1f600) && typed("😀- 😀", 0x1f600, B2H_RELEASED, 0, 0x1f600));
    NEED(typed("++ +", '+', B2H_PRESSED, 0, '+') && typed("+* +", '+', B2H_REPEATED, 0, '+'));
    NEED(typed("+- +", '+', B2H_RELEASED, 0, '+'));
    NEED(typed("-+ -", '-', B2H_PRESSED, 0, '-') && typed("-- -", '-', B2H_RELEASED, 0, '-'));
    NEED(typed("*+ *", '*', B2H_PRESSED, 0, '*') && typed("*- *", '*', B2H_RELEASED, 0, '*'));
    NEED(typed("SP+  ", B2H_KEY_SPACE, B2H_PRESSED, 0, ' ') && typed("SP-  ", B2H_KEY_SPACE, B2H_RELEASED, 0, ' '));

    /* What is held. */
    NEED(typed("LS+s", B2H_KEY_LEFT_SHIFT, B2H_PRESSED, B2H_SHIFT, 0));
    NEED(typed("LC+sc", B2H_KEY_LEFT_CTRL, B2H_PRESSED, B2H_SHIFT | B2H_CTRL, 0));
    NEED(typed("LA+sca", B2H_KEY_LEFT_ALT, B2H_PRESSED, B2H_SHIFT | B2H_CTRL | B2H_ALT, 0));
    NEED(typed("LW+scaw", B2H_KEY_LEFT_WINDOWS, B2H_PRESSED, B2H_SHIFT | B2H_CTRL | B2H_ALT | B2H_WINDOWS, 0));
    NEED(typed("LW-", B2H_KEY_LEFT_WINDOWS, B2H_RELEASED, 0, 0) && typed("LA-", B2H_KEY_LEFT_ALT, B2H_RELEASED, 0, 0));
    NEED(typed("LC-", B2H_KEY_LEFT_CTRL, B2H_RELEASED, 0, 0) && typed("LS-", B2H_KEY_LEFT_SHIFT, B2H_RELEASED, 0, 0));

    /* More than 64 without reading: those who write wait, and nothing is lost. */
    for (int i = 0; i < 64; i++)
        NEED(write_text(typist, i == 0 ? "X+ x" : "X* x"));
    NEED(res2h_stream_write(typist, "X- x", 4, NULL, 0) == ERROR_TIME_LIMIT);
    for (int i = 0; i < 64; i++)
        NEED(b2h_keyboard_read(keyboard, &key, 0) == OK && key.action == (i == 0 ? B2H_PRESSED : B2H_REPEATED));
    NEED(typed("X- x", 'X', B2H_RELEASED, 0, 'x'));

    b2h_keyboard_close(keyboard);
    b2h_keyboard_close(NULL);
    NEED(b2h_keyboard_open(&keyboard) == OK);
    b2h_keyboard_close(keyboard);
    return res2h_stream_close(typist) == OK ? 0 : fail(__LINE__);
}

static int mice(void)
{
    B2hMouse *second = (B2hMouse *)1;

    NEED(b2h_mouse_open(&mouse) == OK && res2h_stream_open(MICE, OPEN_WRITE, &hand, 0) == OK);
    NEED(b2h_mouse_open(&second) == ERROR_IN_USE && !second);
    NEED(b2h_mouse_read(mouse, &moved, 0) == ERROR_TIME_LIMIT);
    NEED(done("12 -3", B2H_MOUSE_MOVED, 12, -3, 0, 0));
    NEED(done("-32767 32767", B2H_MOUSE_MOVED, -32767, 32767, 0, 0));
    NEED(done("@0 0", B2H_MOUSE_PLACED, 0, 0, 0, 0) && done("@32767 32767", B2H_MOUSE_PLACED, 32767, 32767, 0, 0));

    static const char *const buttons[] = { "l", "r", "m", "4", "5", "9", "10", "31", "32" };
    static const int numbers[] = { 1, 2, 3, 4, 5, 9, 10, 31, 32 };

    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; i++) {
        char text[4];

        strcat(strcpy(text, buttons[i]), "+");
        NEED(done(text, B2H_MOUSE_PRESSED, 0, 0, numbers[i], 0));
        text[strlen(text) - 1] = '-';
        NEED(done(text, B2H_MOUSE_RELEASED, 0, 0, numbers[i], 0));
    }
    NEED(done("w+", B2H_MOUSE_WHEEL, 0, 0, 0, 1) && done("w-", B2H_MOUSE_WHEEL, 0, 0, 0, -1));

    for (int i = 0; i < 64; i++)
        NEED(write_text(hand, i % 2 ? "w-" : "w+"));
    NEED(res2h_stream_write(hand, "w+", 2, NULL, 0) == ERROR_TIME_LIMIT);
    for (int i = 0; i < 64; i++)
        NEED(b2h_mouse_read(mouse, &moved, 0) == OK && moved.wheel == (i % 2 ? -1 : 1));

    b2h_mouse_close(mouse);
    b2h_mouse_close(NULL);
    NEED(b2h_mouse_open(&mouse) == OK);
    b2h_mouse_close(mouse);
    return res2h_stream_close(hand) == OK ? 0 : fail(__LINE__);
}

static int both(void)
{
    NEED(b2h_keyboard_open(&keyboard) == OK && b2h_mouse_open(&mouse) == OK);
    NEED(res2h_stream_open(KEYS, OPEN_WRITE, &typist, 0) == OK && res2h_stream_open(MICE, OPEN_WRITE, &hand, 0) == OK);

    Wait waits[] = { { b2h_keyboard_handle(keyboard), WAIT_READ, false },
                     { b2h_mouse_handle(mouse), WAIT_READ, false } };

    NEED(res2h_wait(waits, 2, 0) != OK && !waits[0].ready && !waits[1].ready);
    NEED(write_text(hand, "l+"));
    NEED(res2h_wait(waits, 2, SOON_MS) == OK && !waits[0].ready && waits[1].ready);
    NEED(write_text(typist, "A+ a"));
    NEED(res2h_wait(waits, 2, SOON_MS) == OK && waits[0].ready && waits[1].ready);
    NEED(b2h_keyboard_read(keyboard, &key, 0) == OK && b2h_mouse_read(mouse, &moved, 0) == OK);
    b2h_keyboard_close(keyboard);
    b2h_mouse_close(mouse);
    return 0;
}

static int layout(void)
{
    char before[32], now[32], small[2] = "x";

    NEED(b2h_keyboard_get_layout(before, sizeof before) == OK);
    NEED(b2h_keyboard_get_layout(small, sizeof small) == ERROR_BAD_REQUEST);
    NEED(b2h_keyboard_set_layout("br") == OK);
    NEED(b2h_keyboard_get_layout(now, sizeof now) == OK && strcmp(now, "br") == 0);
    NEED(b2h_keyboard_set_layout("xx") == ERROR_BAD_REQUEST);
    NEED(b2h_keyboard_get_layout(now, sizeof now) == OK && strcmp(now, "br") == 0);
    NEED(b2h_keyboard_set_layout(before) == OK);
    NEED(b2h_keyboard_get_layout(now, sizeof now) == OK && strcmp(now, before) == 0);
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return fail(__LINE__);
    switch (args[1][0]) {
    case 'k': return count < 3 ? fail(__LINE__) : keys(args[2]);
    case 'm': return mice();
    case 'b': return both();
    case 'l': return layout();
    default: return fail(__LINE__);
    }
}

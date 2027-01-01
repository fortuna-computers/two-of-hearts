/* base2h: the keyboard, as the texts of /dev/keyboard/events: doc/internals/input.md. */
#include "keyboard.h"

#include <stdlib.h>
#include <string.h>

#include "events.h"
#include "utilities/utf8.h"

#define SETTINGS "/dev/keyboard/settings"

struct B2hKeyboard {
    Events events;
};

/* The kernel's names of the keys that aren't a character, in the order of the enum, from B2H_KEY_ENTER on. */
static const char names[][4] = {
    "EN",  "ES",  "BS",  "TB",  "SP",  "CL",  "SL",  "NL",  "F1",  "F2",  "F3",  "F4",  "F5",  "F6",  "F7",
    "F8",  "F9",  "F10", "F11", "F12", "F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22",
    "F23", "F24", "PS",  "PB",  "IN",  "HM",  "ED",  "PU",  "PD",  "DL",  "LT",  "RT",  "UP",  "DN",  "MN",
    "LC",  "LS",  "LA",  "LW",  "RC",  "RS",  "RA",  "RW",  "K0",  "K1",  "K2",  "K3",  "K4",  "K5",  "K6",
    "K7",  "K8",  "K9",  "K.",  "KD",  "KX",  "KM",  "KP",  "KE",  "K=",  "K,",
};
_Static_assert(sizeof names / sizeof names[0] == B2H_KEY_PAD_COMMA - B2H_KEY_ENTER + 1, "one for each key");

/* The number of the key with this name, or 0. */
static int key_of(const char *name, size_t size)
{
    uint32_t character;

    if (utf8_decode(name, size, &character) == size)
        return character == UTF8_INVALID ? 0 : (int)character;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strlen(names[i]) == size && memcmp(names[i], name, size) == 0)
            return B2H_KEY_ENTER + (int)i;
    return 0;
}

/* "A+s A": the name, the sign, what is held, and after a space the character. */
static bool understand(const char *text, size_t size, void *to)
{
    static const char signs[] = "+*-";  /* in the order of B2hKeyAction */
    static const char held[] = "scaw"; /* from B2H_SHIFT on */
    B2hKeyEvent event = { 0 };
    size_t at = 1; /* the first byte is always of the name, which may be a sign */

    while (at < size && !memchr(signs, text[at], 3))
        at++;
    if (at >= size || (event.key = key_of(text, at)) == 0)
        return false;
    event.action = (B2hKeyAction)(strchr(signs, text[at]) - signs);
    for (at++; at < size && text[at] != ' '; at++) {
        const char *letter = memchr(held, text[at], 4);

        if (!letter)
            return false;
        event.held |= 1u << (letter - held);
    }
    if (at < size) {
        size_t left = size - ++at;

        if (left == 0 || utf8_decode(text + at, left, &event.character) != left || event.character == UTF8_INVALID)
            return false;
    }
    *(B2hKeyEvent *)to = event;
    return true;
}

Error b2h_keyboard_open(B2hKeyboard **keyboard)
{
    B2hKeyboard *k = malloc(sizeof *k);

    *keyboard = NULL;
    if (!k)
        return ERROR_NO_MEMORY;

    Error e = events_open("/dev/keyboard/events", &k->events);

    if (e != OK) {
        free(k);
        return e;
    }
    *keyboard = k;
    return OK;
}

Error b2h_keyboard_read(B2hKeyboard *keyboard, B2hKeyEvent *event, uint32_t limit_ms)
{
    return events_read(&keyboard->events, understand, event, limit_ms);
}

Handle *b2h_keyboard_handle(B2hKeyboard *keyboard)
{
    return HANDLE(keyboard->events.stream);
}

void b2h_keyboard_close(B2hKeyboard *keyboard)
{
    if (!keyboard)
        return;
    events_close(&keyboard->events);
    free(keyboard);
}

/* ---- The layout ---- */

Error b2h_keyboard_get_layout(char *to, size_t size)
{
    Database *settings;
    Error e = res2h_db_open(SETTINGS, OPEN_READ, &settings, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_get_text(settings, "layout", to, size, NULL);
    res2h_db_close(settings);
    return e;
}

Error b2h_keyboard_set_layout(const char *layout)
{
    Database *settings;
    Error e = res2h_db_open(SETTINGS, OPEN_WRITE, &settings, NULL, 0);

    if (e != OK)
        return e;
    e = res2h_db_set_text(settings, "layout", layout);
    if (e != OK)
        res2h_db_undo(settings);

    Error closed = res2h_db_close(settings);

    return e != OK ? e : closed;
}

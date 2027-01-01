/* For Andre to try base2h: says each event of the keyboard and of the mouse in words, until Escape. Then "all done"
 * and 0, or what failed and 1. Also run by test/user/library.py. */
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

static const char *const key_names[] = {
    "Enter", "Escape", "Backspace", "Tab", "Space", "Caps Lock", "Scroll Lock", "Num Lock",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24",
    "Print Screen", "Pause", "Insert", "Home", "End", "Page Up", "Page Down", "Delete",
    "Left", "Right", "Up", "Down", "Menu",
    "left Ctrl", "left Shift", "left Alt", "left Windows", "right Ctrl", "right Shift", "right Alt", "right Windows",
    "pad 0", "pad 1", "pad 2", "pad 3", "pad 4", "pad 5", "pad 6", "pad 7", "pad 8", "pad 9",
    "pad point", "pad /", "pad *", "pad -", "pad +", "pad Enter", "pad =", "pad comma",
};
_Static_assert(sizeof key_names / sizeof key_names[0] == B2H_KEY_PAD_COMMA - B2H_KEY_ENTER + 1, "one for each key");

/* The character in UTF-8, with its zero. */
static const char *text_of(uint32_t c, char text[5])
{
    size_t size = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    static const unsigned char first[] = { 0, 0, 0xc0, 0xe0, 0xf0 };

    for (size_t i = size; i-- > 1; c >>= 6)
        text[i] = (char)(0x80 | (c & 0x3f));
    text[0] = (char)(first[size] | c);
    text[size] = '\0';
    return text;
}

static void show_key(const B2hKeyEvent *event)
{
    static const char *const actions[] = { "pressed", "repeated", "released" };
    char text[5];

    say("key %s %s",
        event->key >= B2H_KEY_ENTER ? key_names[event->key - B2H_KEY_ENTER] : text_of((uint32_t)event->key, text),
        actions[event->action]);
    if (event->character != 0)
        say(", types '%s'", text_of(event->character, text));
    if (event->held != 0)
        say(", held:%s%s%s%s", event->held & B2H_SHIFT ? " Shift" : "", event->held & B2H_CTRL ? " Ctrl" : "",
            event->held & B2H_ALT ? " Alt" : "", event->held & B2H_WINDOWS ? " Windows" : "");
    say("\n");
}

static void show_mouse(const B2hMouseEvent *event)
{
    switch (event->action) {
    case B2H_MOUSE_MOVED: say("mouse moved %d %d\n", event->x, event->y); break;
    case B2H_MOUSE_PLACED: say("mouse at %d %d\n", event->x, event->y); break;
    case B2H_MOUSE_PRESSED: say("button %d pressed\n", event->button); break;
    case B2H_MOUSE_RELEASED: say("button %d released\n", event->button); break;
    case B2H_MOUSE_WHEEL: say("wheel %s\n", event->wheel > 0 ? "up" : "down"); break;
    }
}

static int failed(const char *what, Error error)
{
    say("failed: %s: %s\n", what, res2h_error_text(error));
    return 1;
}

int main(void)
{
    B2hKeyboard *keyboard;
    B2hMouse *mouse;
    char layout[32];
    Error e = b2h_keyboard_get_layout(layout, sizeof layout);

    if (e != OK)
        return failed("layout", e);
    if ((e = b2h_keyboard_open(&keyboard)) != OK)
        return failed("keyboard", e);
    if ((e = b2h_mouse_open(&mouse)) != OK)
        return failed("mouse", e);
    say("layout %s; type and move the mouse, Escape ends\n", layout);

    Wait waits[] = { { b2h_keyboard_handle(keyboard), WAIT_READ, false },
                     { b2h_mouse_handle(mouse), WAIT_READ, false } };

    while ((e = res2h_wait(waits, 2, FOREVER)) == OK) {
        B2hKeyEvent key;
        B2hMouseEvent moved;

        /* The mouse first: what moved before Escape is still said. */
        if (waits[1].ready) {
            e = b2h_mouse_read(mouse, &moved, 0);
            if (e == OK)
                show_mouse(&moved);
        }
        if ((e == OK || e == ERROR_TIME_LIMIT) && waits[0].ready) {
            e = b2h_keyboard_read(keyboard, &key, 0);
            if (e == OK) {
                show_key(&key);
                if (key.key == B2H_KEY_ESCAPE && key.action == B2H_PRESSED)
                    break;
            }
        }
        if (e == ERROR_STREAM_LOST)
            say("events were lost\n");
        else if (e != OK && e != ERROR_TIME_LIMIT)
            break;
    }
    b2h_mouse_close(mouse);
    b2h_keyboard_close(keyboard);
    if (e != OK)
        return failed("read", e);
    say("all done\n");
    return 0;
}

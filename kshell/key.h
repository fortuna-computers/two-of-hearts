/* A key typed in kshell, from any keyboard. */
#ifndef KSHELL_KEY_H
#define KSHELL_KEY_H

#include <stdint.h>

/* A Unicode character, with Ctrl and a letter as 1 to 26, or one of the constants below. */
typedef uint32_t KshellKey;

#define KEY_CTRL(letter) ((KshellKey)((letter) - 'A' + 1))

enum {
    KEY_ENTER = 0x110000, /* above all characters */
    KEY_TAB,
    KEY_BACKSPACE,
    KEY_DELETE,
    KEY_ESCAPE,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_NEW_SCREEN, /* not a key: the display started again, empty, and all is to be shown again */
    KEY_SCRIPT, /* neither: what follows on the cable, up to KEY_ENTER, is a script's command */
};

#endif

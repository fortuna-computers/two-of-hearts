/* Keys as what xterm would send. */
#include "inside.h"

#define FIRST B2H_KEY_ENTER /* the first key with a name */

/* The keys with a name that always send the same. The others have 0, VTERM_KEY_NONE. */
static const VTermKey named[] = {
    [B2H_KEY_ENTER - FIRST] = VTERM_KEY_ENTER,
    [B2H_KEY_ESCAPE - FIRST] = VTERM_KEY_ESCAPE,
    [B2H_KEY_BACKSPACE - FIRST] = VTERM_KEY_BACKSPACE,
    [B2H_KEY_TAB - FIRST] = VTERM_KEY_TAB,
    [B2H_KEY_INSERT - FIRST] = VTERM_KEY_INS,
    [B2H_KEY_HOME - FIRST] = VTERM_KEY_HOME,
    [B2H_KEY_END - FIRST] = VTERM_KEY_END,
    [B2H_KEY_PAGE_UP - FIRST] = VTERM_KEY_PAGEUP,
    [B2H_KEY_PAGE_DOWN - FIRST] = VTERM_KEY_PAGEDOWN,
    [B2H_KEY_DELETE - FIRST] = VTERM_KEY_DEL,
    [B2H_KEY_LEFT - FIRST] = VTERM_KEY_LEFT,
    [B2H_KEY_RIGHT - FIRST] = VTERM_KEY_RIGHT,
    [B2H_KEY_UP - FIRST] = VTERM_KEY_UP,
    [B2H_KEY_DOWN - FIRST] = VTERM_KEY_DOWN,
    /* Not VTERM_KEY_KP_ENTER, which sends a line feed. */
    [B2H_KEY_PAD_ENTER - FIRST] = VTERM_KEY_ENTER,
};

/* The number pad. */
typedef struct {
    VTermKey key;
    char types;         /* what key sends, unless the program asked for codes */
    VTermKey otherwise; /* when it types nothing, as without Num Lock */
} PadKey;

static const PadKey pad[] = {
    [B2H_KEY_PAD_0 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_0, '0', VTERM_KEY_INS },
    [B2H_KEY_PAD_1 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_1, '1', VTERM_KEY_END },
    [B2H_KEY_PAD_2 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_2, '2', VTERM_KEY_DOWN },
    [B2H_KEY_PAD_3 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_3, '3', VTERM_KEY_PAGEDOWN },
    [B2H_KEY_PAD_4 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_4, '4', VTERM_KEY_LEFT },
    [B2H_KEY_PAD_5 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_5, '5', VTERM_KEY_NONE },
    [B2H_KEY_PAD_6 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_6, '6', VTERM_KEY_RIGHT },
    [B2H_KEY_PAD_7 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_7, '7', VTERM_KEY_HOME },
    [B2H_KEY_PAD_8 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_8, '8', VTERM_KEY_UP },
    [B2H_KEY_PAD_9 - B2H_KEY_PAD_0] = { VTERM_KEY_KP_9, '9', VTERM_KEY_PAGEUP },
    [B2H_KEY_PAD_POINT - B2H_KEY_PAD_0] = { VTERM_KEY_KP_PERIOD, '.', VTERM_KEY_DEL },
    [B2H_KEY_PAD_DIVIDE - B2H_KEY_PAD_0] = { VTERM_KEY_KP_DIVIDE, '/', VTERM_KEY_KP_DIVIDE },
    [B2H_KEY_PAD_MULTIPLY - B2H_KEY_PAD_0] = { VTERM_KEY_KP_MULT, '*', VTERM_KEY_KP_MULT },
    [B2H_KEY_PAD_MINUS - B2H_KEY_PAD_0] = { VTERM_KEY_KP_MINUS, '-', VTERM_KEY_KP_MINUS },
    [B2H_KEY_PAD_PLUS - B2H_KEY_PAD_0] = { VTERM_KEY_KP_PLUS, '+', VTERM_KEY_KP_PLUS },
    [B2H_KEY_PAD_EQUALS - B2H_KEY_PAD_0] = { VTERM_KEY_KP_EQUAL, '=', VTERM_KEY_KP_EQUAL },
    [B2H_KEY_PAD_COMMA - B2H_KEY_PAD_0] = { VTERM_KEY_KP_COMMA, ',', VTERM_KEY_KP_COMMA },
};

static const PadKey *pad_key(int key)
{
    return key >= B2H_KEY_PAD_0 && key <= B2H_KEY_PAD_COMMA && key != B2H_KEY_PAD_ENTER ? &pad[key - B2H_KEY_PAD_0]
                                                                                       : NULL;
}

static VTermKey key_with_name(int key)
{
    if (key >= B2H_KEY_F1 && key <= B2H_KEY_F24)
        return VTERM_KEY_FUNCTION(key - B2H_KEY_F1 + 1); /* vterm sends nothing for those after F12 */
    if (key < FIRST || (size_t)(key - FIRST) >= sizeof named / sizeof named[0])
        return VTERM_KEY_NONE;
    return named[key - FIRST];
}

VTermModifier keys_modifiers(unsigned held)
{
    unsigned m = VTERM_MOD_NONE;

    if (held & B2H_SHIFT)
        m |= VTERM_MOD_SHIFT;
    if (held & B2H_ALT)
        m |= VTERM_MOD_ALT;
    if (held & B2H_CTRL)
        m |= VTERM_MOD_CTRL;
    return (VTermModifier)m;
}

static void send_character(VTerm *vterm, uint32_t character, unsigned held)
{
    VTermModifier with = keys_modifiers(held & (B2H_CTRL | B2H_ALT));

    /* With Alt alone, vterm would send only one byte of a character beyond ASCII. */
    if (with == VTERM_MOD_ALT) {
        vterm_keyboard_key(vterm, VTERM_KEY_ESCAPE, VTERM_MOD_NONE);
        with = VTERM_MOD_NONE;
    }
    vterm_keyboard_unichar(vterm, character, with);
}

/* The keys have the names of capital letters. */
static uint32_t small_letter(uint32_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7 /* × */) ? c + 0x20 : c;
}

void keys_send(VTerm *vterm, const B2hKeyEvent *event)
{
    if (event->action == B2H_RELEASED || (event->held & B2H_WINDOWS))
        return;

    const PadKey *p = pad_key(event->key);

    if (event->character) { /* Shift, if held, is already in it */
        if (p && event->character == (uint32_t)p->types)
            vterm_keyboard_key(vterm, p->key, keys_modifiers(event->held & B2H_ALT));
        else
            send_character(vterm, event->character, event->held & B2H_ALT);
        return;
    }

    VTermKey key = p ? p->otherwise : key_with_name(event->key);

    if (key != VTERM_KEY_NONE)
        vterm_keyboard_key(vterm, key, keys_modifiers(event->held));
    else if ((event->held & (B2H_CTRL | B2H_ALT)) && event->key == B2H_KEY_SPACE)
        send_character(vterm, ' ', event->held);
    else if ((event->held & (B2H_CTRL | B2H_ALT)) && event->key < FIRST)
        send_character(vterm, small_letter((uint32_t)event->key), event->held);
}

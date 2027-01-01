/* A terminal's bytes to keys, and the characters that it can show. See cable-codes.h. */
#include "cable-codes.h"

#include "utilities/utf8.h"

#define SCRIPT_BYTE 0x01

/* ---- Keys ---- */

static bool give(KshellKey *key, KshellKey value)
{
    *key = value;
    return true;
}

/* A byte outside a code. */
static bool parse_text(CableParser *p, unsigned char byte, KshellKey *key)
{
    if ((byte & 0xc0) == 0x80 && p->partial_size > 0) {
        p->partial[p->partial_size++] = (char)byte;
        size_t size = p->partial_size;
        if (size < utf8_size((unsigned char)p->partial[0]))
            return false;
        p->partial_size = 0;
        utf8_decode(p->partial, size, key);
        return *key != UTF8_INVALID;
    }
    p->partial_size = 0; /* an unfinished character is lost */
    if (byte >= 0x80) {
        if (utf8_size(byte) > 0)
            p->partial[p->partial_size++] = (char)byte;
        return false;
    }
    switch (byte) {
    case 0:
        return false;
    case SCRIPT_BYTE:
        return give(key, KEY_SCRIPT);
    case '\r':
    case '\n':
        return give(key, KEY_ENTER);
    case '\t':
        return give(key, KEY_TAB);
    case '\b':
    case 0x7f:
        return give(key, KEY_BACKSPACE);
    default:
        return give(key, byte);
    }
}

/* The codes that end in a letter, after ESC [ or ESC O. */
static bool parse_letter(unsigned char letter, KshellKey *key)
{
    switch (letter) {
    case 'A': return give(key, KEY_UP);
    case 'B': return give(key, KEY_DOWN);
    case 'C': return give(key, KEY_RIGHT);
    case 'D': return give(key, KEY_LEFT);
    case 'F': return give(key, KEY_END);
    case 'H': return give(key, KEY_HOME);
    default: return false;
    }
}

/* The codes with a number: ESC [ 5 ~ */
static bool parse_number(unsigned number, KshellKey *key)
{
    switch (number) {
    case 1:
    case 7: return give(key, KEY_HOME);
    case 3: return give(key, KEY_DELETE);
    case 4:
    case 8: return give(key, KEY_END);
    case 5: return give(key, KEY_PAGE_UP);
    case 6: return give(key, KEY_PAGE_DOWN);
    default: return false;
    }
}

/* What follows ESC [ */
static bool parse_code(CableParser *p, unsigned char byte, KshellKey *key)
{
    if (byte >= '0' && byte <= '9') {
        if (p->number < 2 && p->numbers[p->number] < 10000)
            p->numbers[p->number] = p->numbers[p->number] * 10 + byte - '0';
        return false;
    }
    if (byte == ';') {
        p->number++;
        return false;
    }
    if (byte >= 0x20 && byte < 0x40)
        return false;
    p->state = CABLE_TEXT;
    if (byte == '~')
        return parse_number(p->numbers[0], key);
    if (byte == 'R') {
        p->rows = p->numbers[0];
        p->columns = p->numbers[1];
        return false;
    }
    return parse_letter(byte, key);
}

bool cable_parse(CableParser *p, unsigned char byte, KshellKey *key)
{
    if (byte == 0x1b) {
        bool alone = p->state == CABLE_ESCAPE; /* the one before */

        p->state = CABLE_ESCAPE;
        p->partial_size = 0;
        return alone && give(key, KEY_ESCAPE);
    }
    switch (p->state) {
    case CABLE_TEXT:
        return parse_text(p, byte, key);
    case CABLE_ESCAPE: /* with anything else than these two it is Alt and a key: ignored */
        p->state = byte == '[' ? CABLE_CODE : byte == 'O' ? CABLE_CODE_O : CABLE_TEXT;
        p->numbers[0] = p->numbers[1] = p->number = 0;
        return false;
    case CABLE_CODE:
        return parse_code(p, byte, key);
    case CABLE_CODE_O:
        p->state = CABLE_TEXT;
        return parse_letter(byte, key);
    }
    return false;
}

bool cable_parse_silence(CableParser *p, KshellKey *key)
{
    if (p->state != CABLE_ESCAPE)
        return false;
    p->state = CABLE_TEXT;
    return give(key, KEY_ESCAPE);
}

/* ---- What it can show ---- */

bool cable_can_show(uint32_t c)
{
    static const struct {
        uint32_t first, last;
    } not_shown[] = {
        { 0x0000, 0x001f },   { 0x007f, 0x009f },     /* control characters */
        { 0x00ad, 0x00ad },   { 0x0300, 0x036f },     /* accents that join the letter before */
        { 0x0483, 0x0489 },   { 0x0590, 0x109f },     /* scripts that need more than a grid */
        { 0x1100, 0x11ff },   { 0x1700, 0x1cff },     { 0x1dc0, 0x1dff },
        { 0x200b, 0x200f },   { 0x2028, 0x202e },     { 0x2060, 0x206f },
        { 0x20d0, 0x20ff },   { 0x231a, 0x231b },     { 0x2329, 0x232a },
        { 0x23e9, 0x23f3 },   { 0x2e80, 0xdfff },     /* Chinese, Japanese, Korean */
        { 0xf900, 0xfaff },   { 0xfe00, 0xfe6f },     { 0xfeff, 0xff60 },
        { 0xffe0, 0xfffb },   { 0x10000, UINT32_MAX }, /* also UTF8_INVALID */
    };

    for (size_t i = 0; i < sizeof not_shown / sizeof not_shown[0]; i++)
        if (c >= not_shown[i].first && c <= not_shown[i].last)
            return false;
    return true;
}

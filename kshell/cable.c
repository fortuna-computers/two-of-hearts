/* The terminal at the other end of the console: its bytes to keys, text and colors to its codes. */
#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "pc-link/packet.h"
#include "platform.h"

#define SILENCE_US 50000  /* after it, an ESC was the key and not the start of a code */
#define ANSWER_US  300000 /* how long the terminal may take to tell its size; its answer only counts
                           * after PACKET_QUIET_US, see start_reading */
#define SCRIPT_BYTE 0x01
#define ANSWER_START "\x02"
#define ANSWER_END "\x03"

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

/* ---- The bytes, without the packets of the PC link ---- */

static PacketReader reader;
static char queue[512]; /* the text among them; what doesn't fit is dropped */
static size_t queue_size, queue_read;

static void ignore_packet(void *context, const PacketHeader *header, const void *data, size_t size)
{
    (void)context;
    (void)header;
    (void)data;
    (void)size;
}

static void keep_text(void *context, const char *text, size_t size)
{
    size_t room = sizeof queue - queue_size;

    (void)context;
    if (size > room)
        size = room;
    memcpy(queue + queue_size, text, size);
    queue_size += size;
}

/* The PC link may have read the first half of a packet before its pause. After this zero the rest
 * is a broken packet, and not keys. */
static void start_reading(void)
{
    static const PacketReaderUser user = { .packet = ignore_packet, .text = keep_text };

    queue_size = queue_read = 0;
    packet_reader_init(&reader, &user, NULL);
    packet_reader_add(&reader, "", 1, time_now_us());
}

static bool read_byte(char *byte)
{
    char bytes[64];
    size_t size = 1;

    if (queue_read == queue_size)
        queue_read = queue_size = 0;
    while (queue_size == 0 && size > 0) {
        size = console_read(bytes, sizeof bytes);
        if (size > 0)
            packet_reader_add(&reader, bytes, size, time_now_us());
        else
            packet_reader_quiet(&reader, time_now_us());
    }
    if (queue_size == 0)
        return false;
    *byte = queue[queue_read++];
    return true;
}

/* ---- Reading keys ---- */

static CableParser parser;
static uint64_t last_byte_us;
static KshellKey early[64]; /* typed before the terminal told its size */
static unsigned early_count, early_read;

static bool read_byte_as_key(KshellKey *key, bool *arrived)
{
    char byte;

    *arrived = read_byte(&byte);
    if (!*arrived)
        return time_now_us() - last_byte_us > SILENCE_US && cable_parse_silence(&parser, key);
    last_byte_us = time_now_us();
    return cable_parse(&parser, (unsigned char)byte, key);
}

bool cable_read_key(KshellKey *key)
{
    bool arrived;

    if (early_read < early_count)
        return give(key, early[early_read++]);
    do
        if (read_byte_as_key(key, &arrived))
            return true;
    while (arrived);
    return false;
}

/* ---- The size ---- */

static unsigned columns, rows;

static void send(const char *code)
{
    console_write(code, strlen(code));
}

/* Goes as far as it can to the right and down, and asks where that is. */
void cable_open(void)
{
    uint64_t start = time_now_us();

    start_reading();
    parser = (CableParser){ 0 };
    early_count = early_read = 0;
    send("\0337\033[999;999H\033[6n\0338"); /* back to where it was, at the end */
    while (parser.columns == 0 && time_now_us() - start < ANSWER_US &&
           early_count < sizeof early / sizeof early[0]) {
        bool arrived;

        if (read_byte_as_key(&early[early_count], &arrived))
            early_count++;
        else if (!arrived)
            kshell_wait(1);
    }
    columns = rows = 0;
    /* A smaller one couldn't show the keys of the less mode, or anything at all. */
    if (parser.columns >= 20 && parser.rows >= 4) {
        columns = parser.columns;
        rows = parser.rows;
    }
}

unsigned cable_columns(void)
{
    return columns;
}

unsigned cable_rows(void)
{
    return rows;
}

/* ---- Text ---- */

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

/* No '\n' in it. The colors are put back at once, since the log may be the next one to write. */
static void write_in_line(KshellColor color, const char *text, size_t size)
{
    char piece[64];
    size_t used = (size_t)snprintf(piece, sizeof piece, "\033[0;40;%um",
                                   color < 8 ? 30u + color : 82u + color);

    for (size_t at = 0; at < size;) {
        uint32_t character;
        size_t bytes = utf8_decode(text + at, size - at, &character);

        if (used + 4 > sizeof piece) {
            console_write(piece, used);
            used = 0;
        }
        if (cable_can_show(character)) {
            memcpy(piece + used, text + at, bytes);
            used += bytes;
        } else {
            piece[used++] = '?';
        }
        at += bytes;
    }
    console_write(piece, used);
    send("\033[0m");
}

void cable_write(KshellColor color, const char *text, size_t size)
{
    while (size > 0) {
        const char *newline = memchr(text, '\n', size);
        size_t length = newline ? (size_t)(newline - text) : size;

        if (length > 0)
            write_in_line(color, text, length);
        if (newline) {
            send("\r\n");
            length++;
        }
        text += length;
        size -= length;
    }
}

void cable_answer(const char *command, const char *text, size_t size)
{
    send("\r\n" ANSWER_START);
    send(command);
    send("\n");
    for (size_t from = 0, to; from < size; from = to + 1) {
        for (to = from; to < size && !is_color_mark(text[to]); to++)
            ;
        if (to > from)
            console_write(text + from, to - from);
    }
    send(ANSWER_END "\n");
}

void cable_move(unsigned column, unsigned row)
{
    char code[32];

    snprintf(code, sizeof code, "\033[%u;%uH", row + 1, column + 1);
    send(code);
}

void cable_restart_line(void)
{
    send("\r\033[K");
}

void cable_move_in_line(unsigned column)
{
    char code[16];

    snprintf(code, sizeof code, "\033[%uG", column + 1);
    send(code);
}

/* What had scrolled out of the terminal stays in it. */
void cable_clear(void)
{
    cable_move(0, 0);
    send("\033[2J");
}

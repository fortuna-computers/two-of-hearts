/* The terminal at the other end of the console: reading its keys, and text and colors to its codes. */
#include <stdio.h>
#include <string.h>

#include "internal.h"
#include "pc-link/packet.h"
#include "platform.h"

#define SILENCE_US 50000  /* after it, an ESC was the key and not the start of a code */
#define ANSWER_US  300000 /* how long the terminal may take to tell its size; its answer only counts
                           * after PACKET_QUIET_US, see start_reading */
#define ANSWER_START "\x02"
#define ANSWER_END "\x03"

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

    if (early_read < early_count) {
        *key = early[early_read++];
        return true;
    }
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

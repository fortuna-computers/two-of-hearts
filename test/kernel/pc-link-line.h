/* Two sides of a PC link and the line between them, with an invented clock, for the tests of the
 * connection. Each side has a caller that does what connection.h asks for: it reads, takes
 * messages, sends its own, and comes back when connection_wait_ms says. */
#ifndef PC_LINK_LINE_H
#define PC_LINK_LINE_H

#include "pc-link/connection.h"
#include "test.h"

#define MS 1000ull
#define SECOND (1000 * MS)
#define ON_THE_WAY_MAX 64
#define PC CONNECTION_PC
#define BOARD CONNECTION_BOARD

enum { HELLO = 1, WELCOME, REFUSED, MESSAGE, CONFIRM, STATUS, CONTROL };
enum { ASK = 1, PAUSE, GOODBYE }; /* the numbers of CONTROL; ASK is the document's CHECK */

typedef struct {
    uint64_t arrives_us;
    size_t size;
    uint8_t bytes[2 * PACKET_SIZE_MAX];
} OnTheWay;

typedef struct {
    Connection c;
    uint32_t id; /* the connection that the counts below belong to */
    unsigned to_send, sent, taken;
    bool takes;  /* the messages that arrive */
    bool asleep; /* does nothing at all; what arrives waits */
    bool deaf;   /* what arrives is lost, as while kshell reads the cable */

    /* What is on the way to it. */
    OnTheWay way[ON_THE_WAY_MAX];
    unsigned way_first, way_count;
    uint64_t last_arrives_us;

    /* Text, the alphabet again and again. */
    bool writes_text;
    unsigned text_sent, text_got, text_wrong;

    unsigned packets[CONTROL + 1]; /* that it sent, by type */
    unsigned wrong;                /* messages that aren't what they should be */
} Side;

typedef struct {
    Side side[2];
    uint64_t now_us;
    bool cut;
    uint64_t delay_us;
    /* Changes what goes on the line, or loses it. NULL: nothing happens to it. */
    void (*spoil)(ConnectionSide from, const PacketHeader *h, OnTheWay *on_the_way);

    uint8_t data[PACKET_DATA_MAX + 1]; /* a message being made */
} Line;

static Line *l;

static inline Connection *conn(ConnectionSide side)
{
    return &l->side[side].c;
}

/* ---- Messages ---- */

/* Different in each connection, direction and number. */
static inline size_t fill_message(uint32_t id, ConnectionSide from, unsigned number)
{
    static const size_t sizes[] = { 5, 0, 1, PACKET_DATA_MAX, 300, 17, 254, 1000 };
    size_t size = sizes[number % (sizeof sizes / sizeof sizes[0])];
    uint32_t n = id * 31 + number * 2 + from;

    for (size_t i = 0; i < size; i++) {
        n = n * 1664525 + 1013904223;
        l->data[i] = (n >> 28) ? (uint8_t)(n >> 20) : 0; /* some zeros more */
    }
    return size;
}

static inline void take_messages(ConnectionSide side)
{
    Side *s = &l->side[side];
    const void *data;
    size_t size;

    while (connection_message(&s->c, &data, &size)) {
        size_t wanted = fill_message(s->id, !side, s->taken++);
        s->wrong += size != wanted || memcmp(data, l->data, size) != 0;
        connection_taken(&s->c);
    }
}

static inline void send_messages(ConnectionSide side)
{
    Side *s = &l->side[side];

    while (s->sent < s->to_send &&
           connection_send(&s->c, l->data, fill_message(s->id, side, s->sent)))
        s->sent++;
}

/* ---- The line ---- */

static inline void line_text(void *context, const char *text, size_t size)
{
    Side *s = context;

    for (size_t i = 0; i < size; i++)
        s->text_wrong += text[i] != (char)('a' + s->text_got++ % 26);
}

static inline uint32_t number_at(const uint8_t *from)
{
    return from[0] | (uint32_t)from[1] << 8 | (uint32_t)from[2] << 16 | (uint32_t)from[3] << 24;
}

/* Undoes the COBS of a whole packet's first bytes. */
static inline PacketHeader header_of(const uint8_t *packet)
{
    uint8_t h[13];
    size_t size = 0;

    packet++;
    while (size < sizeof h) {
        unsigned count = *packet++;
        for (unsigned i = 1; i < count && size < sizeof h; i++)
            h[size++] = *packet++;
        if (count < 255 && size < sizeof h)
            h[size++] = 0;
    }
    return (PacketHeader){ h[0], number_at(h + 1), number_at(h + 5), number_at(h + 9) };
}

static inline void put_on_line(ConnectionSide from, const void *bytes, size_t size)
{
    Side *to = &l->side[!from], *s = &l->side[from];
    PacketHeader header = header_of(bytes);

    s->packets[header.type]++;
    if (l->cut)
        return;
    CHECK(to->way_count < ON_THE_WAY_MAX);
    if (to->way_count == ON_THE_WAY_MAX)
        return;

    OnTheWay *w = &to->way[(to->way_first + to->way_count) % ON_THE_WAY_MAX];
    memcpy(w->bytes, bytes, size);
    w->size = size;
    if (l->spoil)
        l->spoil(from, &header, w);
    if (s->writes_text) /* also after a lost packet */
        for (int i = 0; i < 10; i++)
            w->bytes[w->size++] = (uint8_t)('a' + s->text_sent++ % 26);
    if (w->size == 0)
        return;
    /* Nothing overtakes. */
    w->arrives_us = l->now_us + l->delay_us;
    if (w->arrives_us < to->last_arrives_us)
        w->arrives_us = to->last_arrives_us;
    to->last_arrives_us = w->arrives_us;
    to->way_count++;
}

static inline bool arrived(const Side *s)
{
    return s->way_count > 0 && s->way[s->way_first].arrives_us <= l->now_us;
}

/* One turn of its caller's loop. */
static inline void turn(ConnectionSide side)
{
    Side *s = &l->side[side];
    const void *bytes;
    size_t size;
    bool any = false;

    while (arrived(s)) {
        OnTheWay *w = &s->way[s->way_first];
        if (!s->deaf) {
            connection_received(&s->c, w->bytes, w->size, l->now_us);
            any = true;
        }
        s->way_first = (s->way_first + 1) % ON_THE_WAY_MAX;
        s->way_count--;
    }
    if (!any)
        connection_received(&s->c, NULL, 0, l->now_us);

    if (s->c.id != s->id) {
        s->id = s->c.id;
        s->sent = s->taken = 0;
    }
    if (s->takes)
        take_messages(side);
    send_messages(side);
    while ((size = connection_next(&s->c, &bytes, l->now_us)) > 0)
        put_on_line(side, bytes, size);
}

/* Lets this time pass, from one thing that happens to the next. */
static inline void run(uint64_t us)
{
    uint64_t until_us = l->now_us + us;

    for (;;) {
        uint64_t next_us = until_us;

        for (ConnectionSide i = PC; i <= BOARD; i++)
            if (!l->side[i].asleep)
                turn(i);
        for (ConnectionSide i = PC; i <= BOARD; i++) {
            Side *s = &l->side[i];
            if (s->asleep)
                continue;
            uint32_t wait_ms = connection_wait_ms(&s->c, l->now_us);
            CHECK(wait_ms > 0 && wait_ms <= 1000); /* or its caller would never rest */
            if (wait_ms == 0)
                wait_ms = 1;
            if (l->now_us + wait_ms * MS < next_us)
                next_us = l->now_us + wait_ms * MS;
            if (s->way_count > 0 && s->way[s->way_first].arrives_us < next_us)
                next_us = s->way[s->way_first].arrives_us;
        }
        if (l->now_us == until_us)
            return;
        l->now_us = next_us;
    }
}

/* Two sides that have never spoken. */
static inline void line_init(void)
{
    memset(l, 0, sizeof *l);
    l->now_us = 7 * SECOND;
    l->delay_us = 1 * MS;
    for (ConnectionSide i = PC; i <= BOARD; i++) {
        connection_init(conn(i), i, line_text, &l->side[i]);
        l->side[i].takes = true;
    }
}

static inline void line_open(uint32_t id)
{
    Side *s = &l->side[PC];

    connection_open(&s->c, id, l->now_us);
    s->id = id;
    s->sent = s->taken = 0;
}

/* All that both sides were to send arrived, once, in order and equal. */
static inline bool all_arrived(void)
{
    const Side *a = &l->side[PC], *b = &l->side[BOARD];

    return a->sent == a->to_send && b->sent == b->to_send && a->taken == b->to_send &&
           b->taken == a->to_send && a->wrong == 0 && b->wrong == 0;
}

#endif

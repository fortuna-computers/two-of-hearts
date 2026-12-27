#include "connection.h"

#include <string.h>

#define HELLO_EVERY_US 200000
#define CHECK_AFTER_US 200000 /* without news of what we sent */
#define SIGN_EVERY_US 1000000
#define SILENCE_US 5000000
#define WAIT_MAX_US 1000000

typedef enum { HELLO = 1, WELCOME, REFUSED, MESSAGE, CONFIRM, STATUS, CONTROL } PacketType;
typedef enum { CHECK = 1, PAUSE, GOODBYE } ControlNumber;

static uint32_t get_u32(const void *from)
{
    const uint8_t *bytes = from;

    return bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

/* ---- States ---- */

/* The board has it open, or the PC knows that it does. */
static bool is_live(const Connection *c)
{
    return c->state == CONNECTION_OPEN || c->state == CONNECTION_PAUSED;
}

static void update_paused(Connection *c)
{
    if (is_live(c))
        c->state = c->our_pause || c->their_pause ? CONNECTION_PAUSED : CONNECTION_OPEN;
}

static void start_clocks(Connection *c, uint64_t now_us)
{
    c->heard_us = c->sent_us = c->news_us = now_us;
}

/* Messages that arrived stay, to be taken. So does our own pause: it isn't the connection's. */
static void end(Connection *c, ConnectionEnd why)
{
    c->state = CONNECTION_CLOSED;
    c->end = why;
    c->welcome_due = c->pause_due = c->status_due = c->confirm_due = false;
    c->their_pause = false;
}

static void start(Connection *c, ConnectionState state, uint32_t id, uint64_t now_us)
{
    c->state = state;
    c->id = id;
    c->goodbye_due = c->welcome_due = c->refused_due = c->status_due = c->confirm_due = false;
    c->their_pause = false;
    memset(&c->out, 0, sizeof c->out);
    memset(&c->in, 0, sizeof c->in);
    start_clocks(c, now_us);
}

/* ---- Receiving ---- */

static void hear_hello(Connection *c, uint32_t id, uint32_t version)
{
    if (version != CONNECTION_VERSION) {
        end(c, CONNECTION_OTHER_VERSION);
        c->other_version = version;
        c->goodbye_due = false; /* the new PC tool has the line now */
        c->refused_due = true;
        c->refused_id = id;
        return;
    }
    /* The same again means that our WELCOME was lost. */
    if (!is_live(c) || id != c->id)
        start(c, CONNECTION_OPEN, id, c->now_us);
    c->welcome_due = true;
}

static void hear_confirmed(Connection *c, uint32_t confirmed)
{
    if (confirmed <= c->out.confirmed || confirmed > c->out.next_new)
        return;
    c->out.confirmed = confirmed;
    if (c->out.next_to_send < confirmed)
        c->out.next_to_send = confirmed;
    c->news_us = c->now_us;
}

static void hear_message(Connection *c, uint32_t number, const void *data, size_t size)
{
    if (number < c->in.expected)
        return;
    if (number > c->in.expected || c->in.expected - c->in.taken == CONNECTION_MESSAGES) {
        if (!c->in.told_missed) {
            c->in.told_missed = true;
            c->missed++;
            c->status_due = true;
            c->in.answered = 0;
        }
        return;
    }
    ConnectionMessage *m = &c->in_messages[number % CONNECTION_MESSAGES];
    m->size = size;
    memcpy(m->data, data, size);
    c->in.expected++;
    c->in.told_missed = false;
}

/* The other side expects this message next. Bytes never overtake each other, so what it says is
 * exact, but only about what was sent before it was asked. */
static void hear_status(Connection *c, uint32_t expected, uint32_t answered)
{
    uint32_t sent_before = answered == 0 ? c->out.next_to_send : c->out.check_end;

    c->news_us = c->now_us;
    if (answered != 0 && (answered != c->out.check || c->out.went_back))
        return;
    if (expected < c->out.confirmed || expected >= sent_before)
        return;
    c->out.next_to_send = expected;
    c->out.went_back = true;
}

static bool is_well_formed(const PacketHeader *h, size_t size)
{
    switch (h->type) {
    case HELLO:
    case WELCOME:
    case REFUSED:
    case STATUS:
        return size == 4;
    case MESSAGE:
        return true;
    case CONFIRM:
        return size == 0;
    case CONTROL:
        return h->number == CHECK ? size == 4
                                  : (h->number == PAUSE || h->number == GOODBYE) && size == 0;
    default:
        return false;
    }
}

/* While the PC waits for the board's answer. */
static void hear_answer(Connection *c, uint8_t type, uint32_t version)
{
    if (type == WELCOME && version == CONNECTION_VERSION) {
        c->state = CONNECTION_OPEN;
        start_clocks(c, c->now_us);
        update_paused(c);
    } else if (type == REFUSED) {
        end(c, CONNECTION_OTHER_VERSION);
        c->other_version = version;
    }
}

static void hear_packet(void *context, const PacketHeader *h, const void *data, size_t size)
{
    Connection *c = context;

    if (!is_well_formed(h, size))
        return;
    if (h->type == HELLO) {
        if (c->side != CONNECTION_BOARD)
            return;
        hear_hello(c, h->connection, get_u32(data));
    } else if (h->connection != c->id) {
        return;
    } else if (c->state == CONNECTION_OPENING) {
        if (h->type == WELCOME || h->type == REFUSED)
            hear_answer(c, h->type, get_u32(data));
        return;
    }
    if (!is_live(c))
        return;

    c->heard_us = c->now_us;
    if (c->their_pause) {
        c->their_pause = false;
        start_clocks(c, c->now_us);
    }
    hear_confirmed(c, h->confirmed);

    if (h->type == MESSAGE) {
        hear_message(c, h->number, data, size);
    } else if (h->type == STATUS) {
        hear_status(c, h->number, get_u32(data));
    } else if (h->type == CONTROL && h->number == CHECK) {
        c->status_due = true;
        c->in.answered = get_u32(data);
    } else if (h->type == CONTROL && h->number == PAUSE) {
        c->their_pause = true;
    } else if (h->type == CONTROL && h->number == GOODBYE) {
        end(c, CONNECTION_SAID_GOODBYE);
    }
    update_paused(c);
}

static void hear_text(void *context, const char *text, size_t size)
{
    Connection *c = context;

    c->text(c->context, text, size);
}

void connection_received(Connection *c, const void *bytes, size_t size, uint64_t now_us)
{
    c->now_us = now_us;
    if (size > 0) {
        packet_reader_add(&c->reader, bytes, size, now_us);
        c->quiet_us = now_us + PACKET_QUIET_US;
        return;
    }
    packet_reader_quiet(&c->reader, now_us);
    if (now_us >= c->quiet_us)
        c->quiet_us = 0;
    if ((c->state == CONNECTION_OPEN || c->state == CONNECTION_OPENING) &&
        now_us >= c->heard_us + SILENCE_US)
        end(c, CONNECTION_SILENT);
}

/* ---- Sending ---- */

typedef enum {
    SEND_NOTHING,
    SEND_GOODBYE,
    SEND_HELLO,
    SEND_WELCOME,
    SEND_REFUSED,
    SEND_PAUSE,
    SEND_STATUS,
    SEND_MESSAGE,
    SEND_CHECK,
    SEND_CONFIRM,
} Sending;

static bool waits_for_news(const Connection *c)
{
    return c->out.next_to_send > c->out.confirmed;
}

/* The order is the protocol's. */
static Sending choose(const Connection *c, uint64_t now_us)
{
    if (c->goodbye_due)
        return SEND_GOODBYE;
    if (c->our_pause && !c->pause_due)
        return SEND_NOTHING;
    if (c->refused_due)
        return SEND_REFUSED;
    if (c->state == CONNECTION_OPENING)
        return now_us >= c->hello_us ? SEND_HELLO : SEND_NOTHING;
    if (!is_live(c))
        return SEND_NOTHING;
    /* The end of our own pause is said even so. If both sides had paused, each would otherwise
     * wait for the other. */
    if (c->their_pause)
        return c->confirm_due ? SEND_CONFIRM : SEND_NOTHING;
    if (c->welcome_due)
        return SEND_WELCOME;
    if (c->pause_due)
        return SEND_PAUSE;
    if (c->status_due)
        return SEND_STATUS;
    if (c->out.next_to_send < c->out.next_new)
        return SEND_MESSAGE;
    if (waits_for_news(c) && now_us >= c->news_us + CHECK_AFTER_US)
        return SEND_CHECK;
    if (c->confirm_due || c->in.taken != c->in.told_taken || now_us >= c->sent_us + SIGN_EVERY_US)
        return SEND_CONFIRM;
    return SEND_NOTHING;
}

static size_t build(Connection *c, PacketType type, uint32_t number, const void *data, size_t size)
{
    PacketHeader h = { (uint8_t)type, c->id, number, c->in.taken };

    c->in.told_taken = c->in.taken;
    c->confirm_due = false;
    return packet_build(&h, data, size, c->packet);
}

static size_t build_u32(Connection *c, PacketType type, uint32_t number, uint32_t value)
{
    uint8_t data[4] = { (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
                        (uint8_t)(value >> 24) };

    return build(c, type, number, data, sizeof data);
}

/* Its connection isn't ours, so it can't confirm anything. */
static size_t build_refused(Connection *c)
{
    PacketHeader h = { REFUSED, c->refused_id, 0, 0 };
    static const uint8_t version[4] = { CONNECTION_VERSION };

    return packet_build(&h, version, sizeof version, c->packet);
}

static size_t build_message(Connection *c, uint64_t now_us)
{
    uint32_t number = c->out.next_to_send++;
    const ConnectionMessage *m = &c->out_messages[number % CONNECTION_MESSAGES];

    if (number < c->out.never_sent)
        c->resent++;
    else
        c->out.never_sent = number + 1;
    c->news_us = now_us;
    return build(c, MESSAGE, number, m->data, m->size);
}

static size_t build_check(Connection *c, uint64_t now_us)
{
    c->out.check++;
    c->out.check_end = c->out.next_to_send;
    c->out.went_back = false;
    c->news_us = now_us;
    return build_u32(c, CONTROL, CHECK, c->out.check);
}

size_t connection_next(Connection *c, const void **bytes, uint64_t now_us)
{
    size_t size = 0;

    switch (choose(c, now_us)) {
    case SEND_NOTHING:
        return 0;
    case SEND_GOODBYE:
        c->goodbye_due = false;
        size = build(c, CONTROL, GOODBYE, NULL, 0);
        break;
    case SEND_HELLO:
        c->hello_us = now_us + HELLO_EVERY_US;
        size = build_u32(c, HELLO, 0, CONNECTION_VERSION);
        break;
    case SEND_WELCOME:
        c->welcome_due = false;
        size = build_u32(c, WELCOME, 0, CONNECTION_VERSION);
        break;
    case SEND_REFUSED:
        c->refused_due = false;
        size = build_refused(c);
        break;
    case SEND_PAUSE:
        c->pause_due = false;
        size = build(c, CONTROL, PAUSE, NULL, 0);
        break;
    case SEND_STATUS:
        c->status_due = false;
        size = build_u32(c, STATUS, c->in.expected, c->in.answered);
        break;
    case SEND_MESSAGE:
        size = build_message(c, now_us);
        break;
    case SEND_CHECK:
        size = build_check(c, now_us);
        break;
    case SEND_CONFIRM:
        size = build(c, CONFIRM, 0, NULL, 0);
        break;
    }
    c->sent_us = now_us;
    *bytes = c->packet;
    return size;
}

static uint64_t earliest(uint64_t a, uint64_t b)
{
    return a < b ? a : b;
}

uint32_t connection_wait_ms(const Connection *c, uint64_t now_us)
{
    uint64_t until_us = now_us + WAIT_MAX_US;

    if (choose(c, now_us) != SEND_NOTHING)
        return 0;
    if (c->quiet_us)
        until_us = earliest(until_us, c->quiet_us);
    if (c->state == CONNECTION_OPENING || c->state == CONNECTION_OPEN)
        until_us = earliest(until_us, c->heard_us + SILENCE_US);
    if (c->state == CONNECTION_OPENING && !c->our_pause)
        until_us = earliest(until_us, c->hello_us);
    if (c->state == CONNECTION_OPEN) {
        until_us = earliest(until_us, c->sent_us + SIGN_EVERY_US);
        if (waits_for_news(c))
            until_us = earliest(until_us, c->news_us + CHECK_AFTER_US);
    }
    /* Rounded up, or the caller would come back just before the time, again and again. */
    return until_us <= now_us ? 0 : (uint32_t)((until_us - now_us + 999) / 1000);
}

/* ---- The rest of the interface ---- */

void connection_init(Connection *c, ConnectionSide side,
                     void (*text)(void *context, const char *text, size_t size), void *context)
{
    /* On the board, text is keys for kshell, so what is left of a broken packet isn't text. */
    static const PacketReaderUser pc = { hear_packet, hear_text, .saves_text = true };
    static const PacketReaderUser board = { hear_packet, hear_text, .saves_text = false };

    memset(c, 0, sizeof *c);
    c->side = side;
    c->text = text;
    c->context = context;
    packet_reader_init(&c->reader, side == CONNECTION_PC ? &pc : &board, c);
}

void connection_open(Connection *c, uint32_t id, uint64_t now_us)
{
    c->our_pause = c->pause_due = false;
    start(c, CONNECTION_OPENING, id, now_us);
    c->hello_us = now_us;
}

void connection_close(Connection *c)
{
    if (c->state == CONNECTION_CLOSED)
        return;
    end(c, CONNECTION_SAID_GOODBYE);
    c->goodbye_due = true;
}

bool connection_send(Connection *c, const void *data, size_t size)
{
    if (!is_live(c) || size > PACKET_DATA_MAX ||
        c->out.next_new - c->out.confirmed == CONNECTION_MESSAGES)
        return false;
    ConnectionMessage *m = &c->out_messages[c->out.next_new++ % CONNECTION_MESSAGES];
    m->size = size;
    if (size > 0)
        memcpy(m->data, data, size);
    return true;
}

bool connection_message(const Connection *c, const void **data, size_t *size)
{
    if (c->in.taken == c->in.expected)
        return false;
    const ConnectionMessage *m = &c->in_messages[c->in.taken % CONNECTION_MESSAGES];
    *data = m->data;
    *size = m->size;
    return true;
}

void connection_taken(Connection *c)
{
    if (c->in.taken != c->in.expected)
        c->in.taken++;
}

void connection_pause(Connection *c)
{
    if (c->our_pause)
        return;
    c->our_pause = true;
    c->pause_due = is_live(c);
    c->confirm_due = false;
    update_paused(c);
}

void connection_resume(Connection *c, uint64_t now_us)
{
    if (!c->our_pause)
        return;
    c->our_pause = c->pause_due = false;
    update_paused(c);
    if (is_live(c)) {
        start_clocks(c, now_us);
        c->confirm_due = true;
    }
}

/* A connection of the PC link: messages that arrive once and in order, both ways, over a line that
 * loses and damages bytes. Only calculates, as packet.h does: its caller reads and writes the line
 * and says what time it is, from any clock that never goes back. The PC's side uses it too.
 * It has no lock: never two threads at once with the same Connection.
 * Full description: doc/internals/pc-link.md */
#ifndef CONNECTION_H
#define CONNECTION_H

#include "packet.h"

#define CONNECTION_VERSION 3 /* of the protocol */
#define CONNECTION_MESSAGES 2 /* that may wait to be confirmed, in each direction */

typedef enum { CONNECTION_PC, CONNECTION_BOARD } ConnectionSide;

typedef enum {
    CONNECTION_CLOSED,
    CONNECTION_OPENING, /* only the PC: waits for the board's answer */
    CONNECTION_OPEN,
    CONNECTION_PAUSED, /* by either side */
} ConnectionState;

/* Why it is closed. */
typedef enum {
    CONNECTION_NEVER_OPENED,
    CONNECTION_SAID_GOODBYE,  /* either side */
    CONNECTION_SILENT,        /* nothing from the other side for 5 s */
    CONNECTION_OTHER_VERSION, /* other_version says which */
} ConnectionEnd;

typedef struct {
    size_t size;
    uint8_t data[PACKET_DATA_MAX];
} ConnectionMessage;

/* About 26 KB, allocated by the caller, who reads only the first fields. */
typedef struct {
    ConnectionState state;
    ConnectionEnd end;
    uint32_t other_version;
    uint32_t id; /* of the last connection. Another one: a new PC tool took the place of the old */
    unsigned resent; /* messages sent again, since connection_init */
    unsigned missed; /* times that a message of the other side was found missing, since then too */

    /* The rest is only for connection.c. */
    ConnectionSide side;
    void (*text)(void *context, const char *text, size_t size);
    void *context;

    /* What connection_next still has to send. */
    bool goodbye_due, welcome_due, refused_due, pause_due, status_due, confirm_due;
    uint32_t refused_id;
    bool our_pause, their_pause;

    uint64_t now_us;   /* during connection_received */
    uint64_t heard_us; /* the last valid packet of this connection */
    uint64_t sent_us;  /* our last packet */
    uint64_t news_us;  /* the last news of what we sent, or the last time we asked */
    uint64_t hello_us; /* when the next one goes */
    uint64_t quiet_us; /* when the reader must hear that nothing arrived, or 0 */

    /* Numbers of messages, from 0 in each connection. A message's place is its number % CONNECTION_MESSAGES. */
    struct {
        uint32_t confirmed;    /* all before this one were */
        uint32_t next_to_send; /* goes back when some were lost */
        uint32_t never_sent;   /* the first one that never was on the line */
        uint32_t next_new;     /* the next connection_send */
        uint32_t check;        /* the number of the last CHECK */
        uint32_t check_end;    /* next_to_send when it was sent */
        bool went_back;        /* since that CHECK */
    } out;
    struct {
        uint32_t taken;
        uint32_t expected;
        uint32_t answered; /* what the STATUS that is due answers */
        bool told_missed;  /* that the expected one is missing */
        uint32_t told_taken; /* the last taken that the other side was told */
    } in;

    PacketReader reader;
    ConnectionMessage out_messages[CONNECTION_MESSAGES], in_messages[CONNECTION_MESSAGES];
    uint8_t packet[PACKET_SIZE_MAX]; /* what connection_next gave */
} Connection;

/* text gets what arrives outside the packets, during connection_received. */
void connection_init(Connection *c, ConnectionSide side,
                     void (*text)(void *context, const char *text, size_t size), void *context);

/* The PC's side. id is random and not 0. Forgets an earlier connection. */
void connection_open(Connection *c, uint32_t id, uint64_t now_us);

/* The goodbye is the next packet. Messages that weren't confirmed may be lost. */
void connection_close(Connection *c);

/* The bytes that arrived; size 0: nothing had arrived by now. Silence is only judged then, so
 * call it also when there is nothing. */
void connection_received(Connection *c, const void *bytes, size_t size, uint64_t now_us);

/* The next packet to put on the line, whole, or 0. It stays valid until the next call. */
size_t connection_next(Connection *c, const void **bytes, uint64_t now_us);

/* The most time to wait before connection_received and connection_next, if nothing arrives and
 * nothing is sent. Never more than 1 s. */
uint32_t connection_wait_ms(const Connection *c, uint64_t now_us);

/* Copies the message, of 0 to PACKET_DATA_MAX bytes. False: it is larger, the connection isn't
 * open, or CONNECTION_MESSAGES are waiting to be confirmed. */
bool connection_send(Connection *c, const void *data, size_t size);

/* The oldest message that arrived, or false. It stays until connection_taken, which confirms it,
 * or until another connection opens. */
bool connection_message(const Connection *c, const void **data, size_t *size);
void connection_taken(Connection *c);

/* The pause is the next packet, and then connection_next gives nothing until the resume, not even
 * to a new connection. */
void connection_pause(Connection *c);
void connection_resume(Connection *c, uint64_t now_us);

#endif

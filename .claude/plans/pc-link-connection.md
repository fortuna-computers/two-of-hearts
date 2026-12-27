# The connection (3.2b)

Goal: `kernel/pc-link/connection.c`, with which two sides exchange messages that arrive once and in order, over a line that loses and damages bytes. After 3.2a, whose `packet.h` it uses. Nobody calls it yet: 3.5a is the first.

Decisions: `modules/kernel/pc-link.md`, all three entries. What the connection promises: `design.md` "The protocol".

## Packet types

`confirmed` is always the number of messages of this connection that the sender of the packet has taken. `number` is 0 where the table says nothing.

| Type | Name | From | Contents |
|---|---|---|---|
| 1 | HELLO | PC | data: the version of the protocol, u32 (now 1) |
| 2 | WELCOME | board | data: the same version. Answers each HELLO |
| 3 | REFUSED | board | data: the board's version, when it is another |
| 4 | MESSAGE | both | `number`: 0 for the first of the connection, then 1, 2...; data: the message |
| 5 | CONFIRM | both | only `confirmed`; also the sign of life |
| 6 | STATUS | both | `number`: the message expected next; data: u32, 0 when a message was missed, else the CHECK it answers |
| 7 | CONTROL | both | `number`: 1 CHECK, with data u32, its number, from 1; 2 PAUSE; 3 GOODBYE |

The header and the data of HELLO and REFUSED must never change, so that any two versions understand that they differ. A packet with an unknown type, a wrong size of data or another connection's number is ignored, except a HELLO.

## Interface

```c
#define CONNECTION_VERSION 1

typedef enum { CONNECTION_PC, CONNECTION_BOARD } ConnectionSide;
typedef enum {
    CONNECTION_CLOSED,
    CONNECTION_OPENING, /* only the PC: waits for the board's answer */
    CONNECTION_OPEN,
    CONNECTION_PAUSED,  /* by either side */
} ConnectionState;
typedef enum {
    CONNECTION_NEVER_OPENED,
    CONNECTION_SAID_GOODBYE,  /* either side */
    CONNECTION_SILENT,        /* nothing from the other side for 5 s */
    CONNECTION_OTHER_VERSION, /* other_version says which */
} ConnectionEnd;

/* text gets what arrives outside the packets. */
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
 * nothing is sent. */
uint32_t connection_wait_ms(const Connection *c, uint64_t now_us);

/* Copies the message. False: not open, or 8 are waiting to be confirmed. */
bool connection_send(Connection *c, const void *data, size_t size);

/* The oldest message that arrived, or false. It stays until connection_taken, which confirms it. */
bool connection_message(const Connection *c, const void **data, size_t *size);
void connection_taken(Connection *c);

/* The pause is the next packet, and then connection_next gives nothing until the resume. */
void connection_pause(Connection *c);
void connection_resume(Connection *c, uint64_t now_us);
```

`Connection` is a struct in the header, allocated by the caller (about 77 KB: 8 messages each way, the reader, one built packet). Its caller reads these fields: `state`, `end`, `other_version`, `id` (another one: a new PC tool took the place of the old), and the counts `resent` and `missed`. Not from two threads at once: the caller has the lock. Say all this in the header.

A message of size 0 is allowed. One above `PACKET_DATA_MAX` is the caller's mistake: `connection_send` gives false.

## Rules

Sending:
- 8 places in a ring, by `number % 8`. Three numbers: `confirmed` (the oldest not confirmed), `next_to_send`, `next_new`.
- A `confirmed` that arrives counts only if it is between the present one and `next_new`. If it passes `next_to_send`, that moves up too.
- "News" is a `confirmed` that grew, a STATUS, or a message sent. After 200 ms without news and with sent messages not confirmed: a CHECK with a new number, and again every 200 ms. A slow receiver is so asked 5 times a second, which costs nothing.
- A STATUS with 0 (missed), or with the number of the last CHECK if we haven't gone back since that CHECK: when its `number` is before `next_to_send`, go back to it. Else all arrived, and only the taking is late.
- Numbers never start again within a connection (u32, 4 billion messages).

Receiving:
- The number expected: kept in the ring, 8 places. The sender can't have more on the way; if one still finds no place, treat it as missed.
- An earlier number: ignored. A later one: ignored, and a STATUS with 0, once, until the expected one arrives.
- CHECK: a STATUS with its number, filled in when `connection_next` builds it.

`connection_next`, in this order: goodbye; hello, welcome or refused; pause; STATUS; messages; CHECK; CONFIRM, if `confirmed` changed since the last packet we sent or if we sent nothing for 1 s. While paused, only the goodbye.

Opening and closing:
- The PC sends HELLO at once and every 200 ms, up to 5 s, then `CONNECTION_SILENT`. While opening it ignores all but WELCOME and REFUSED.
- The board, on a HELLO with its version: another id than the open one's, or closed: everything starts from zero, messages not taken are dropped, and it is open. The same id while open: only WELCOME again, since the first was lost.
- Another version: the board closes what was open and answers REFUSED.
- 5 s without a valid packet of this connection: closed. Then nothing is sent.
- GOODBYE: closed. The messages that had arrived can still be taken, after this and after silence, until the next opening.
- The board sends nothing before a HELLO.

Pause:
- PAUSE arrives: `CONNECTION_PAUSED`, clocks stopped, for as long as it takes. Any other packet of this connection ends it, and all the clocks start from then.
- Our own pause and the other side's are kept apart: the state is `CONNECTION_PAUSED` with either, a packet that arrives ends only the other side's, and `connection_resume` only ours.
- `connection_resume`: the clocks start from now, and a CONFIRM goes at once, so that the other side goes on too.
- Messages that were on the way when the board paused are lost, and found by the CHECK.
- `connection_send` works while paused, until the 8 places are full.

## Steps

1. `connection.h`, `connection.c`, and the tests with a perfect line.
2. The tests with losses, one by one, then the long one.
3. `doc/internals/pc-link.md`: the types, a drawing in text of an opening, a lost message and a pause, the times, what a caller's loop does, and the reference of `connection.h`; `connection.h` in the README, "Other headers".
4. The Code map in `modules/kernel/pc-link.md`.

The caller's loop, for the document: read what arrived, waiting at most `connection_wait_ms`; `connection_received`, also with nothing; take the messages; then `connection_next` and write, until it gives 0.

## Tests

`test/kernel/pc-link-connection.c`, also in `test/nano/tests.txt`. Two `Connection`s from `mem_alloc`, an invented clock, and between them a line that the test can cut, delay and damage. Run `make test`, `make test-threads`, and on the board `make nano-test TESTS="pc-link"`.

- Opening; the first HELLO lost; the WELCOME lost; nobody there: closed after 5 s, and not at 4.9.
- Another version: refused, `other_version` right, the board closed.
- The board sends nothing before a HELLO, for 10 s.
- 100 messages each way at once, sizes 0, 1 and 4,224 among them: once, in order, equal.
- The ninth `connection_send` without a confirmation is refused, and works after one was taken.
- A receiver that takes nothing for 60 s: nothing is resent (`resent` 0), the connection stays open, and then goes on.
- Lost, in turn: the first of 8 messages, one in the middle, the last, a CONFIRM, the STATUS, the CHECK, its answer, and a resent message. Each message still arrives once.
- A damaged message with 7 behind it: resent once from there, without waiting 200 ms.
- 10 s idle: signs of life each second, open on both sides.
- The line cut: both close at 5 s, with `CONNECTION_SILENT`. A late read, 6 s after the last, with bytes that had arrived: stays open.
- Goodbye from each side, also while paused; messages that arrived before it can be taken.
- A second PC tool, with another id, while messages of the first are on the way in both directions: none of them reaches the new connection.
- Pause of 60 s with messages on the way, which are lost: both stay open, and all arrive after the resume. The PAUSE itself lost: the PC closes after 5 s.
- Text between the packets, both ways: whole and in order.
- Packets with an unknown type, a wrong size of data, a `confirmed` that is too large, a STATUS for an old CHECK: ignored.

`test/pc/pc-link-noise.c`, only on the PC, in the Makefile's `FILES` (one thread, so not under ThreadSanitizer): random runs with messages both ways, pauses, receivers of random speed, and a line that flips bits, loses and adds bytes, and loses whole stretches, at several rates. A message must arrive once, in order and equal. A connection that closes by silence is allowed only at the highest rates. The start number of each run is printed when it fails, and can be given as an argument to repeat it. As many runs as fit in 2 s; run it once for some minutes before the commit, and say in its message how many runs that was.

## Left open

- The times (200 ms, 1 s, 5 s) are first picks: OPEN_QUESTIONS.
- A board that restarts while it is paused never ends the pause: the PC tool sees the text of the start, and decides (3.6a).

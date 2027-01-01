# PC link

A program on a PC talks to Two of Hearts over the Type-C cable or, in the emulator, a socket:
mostly to run tests, and to look into the running system. The same cable carries the log and
[kshell](../user/kshell.md) as plain text, so what the link sends goes in packets between the
text.

In the kernel it is the module `pc-link`, in the [emulator](emulator.md#the-link) and on the
[Nano](nano.md#the-pc-link). On the PC, a Python package makes the requests: [PC scripts](pc-tool.md).
This page has what is needed to write another program like it, from the bytes on the cable up to
the requests, and then the reference of the C code. Both sides can use the same code for the packets (`kernel/pc-link/packet.h`) and for the
connection (`connection.h` beside it), which sends messages again until they arrive.

- [A packet](#a-packet)
- [Examples](#examples-byte-by-byte)
- [Finding packets among text](#finding-packets-among-text)
- [The connection](#the-connection): types of packets, opening, messages, silence, pause
- [Requests](#requests): what the messages say
- [The module](#the-module): its values and actions
- [pc-link.h](#pc-linkh)
- [packet.h](#packeth)
- [connection.h](#connectionh)

## A packet

On the cable: a zero byte, the contents in COBS, a zero byte. COBS is a way to write bytes
without any zero, so a zero is always the start or the end of a packet.

The contents, with little-endian numbers:

| Offset | Field | |
|---|---|---|
| 0 | `type` | 1 to 7 |
| 1 | `connection` | 32 bits: the number of the connection |
| 5 | `number` | 32 bits: its meaning depends on the type |
| 9 | `confirmed` | 32 bits: how many messages of the other side were taken |
| 13 | data | 0 to 4,224 bytes |
| end | CRC-32 | 32 bits: of all before it, as zlib's |

COBS cuts the contents at each zero, and drops the zeros. Each group is one byte with its
size, itself included, and then its bytes:

- A group shorter than 255 stands for its bytes and a zero, except the last one, which has no
  zero after it.
- 254 bytes without a zero are the group `ff` and the bytes, with no zero after them.
- If the contents end with a group `ff`, nothing follows it. Some programs write an empty
  group (`01`) there: the reader accepts both.

The largest packet has 4,260 bytes: 4,241 of contents, 17 of COBS and the 2 zeros.

The type is always below 8, a byte that [text can't have](#finding-packets-among-text). So a
packet is never taken for text.

## Examples, byte by byte

All of connection 0x12345678. The tests compare the code with these, which another program
made.

Type 1, number 0, confirmed 0, data `02 00 00 00`:

```
00 06 01 78 56 34 12 01 01 01 01 01 01 01 02 02
01 01 05 dd 36 77 82 00
```

Type 2, number 0, confirmed 0, data `02 00 00 00`:

```
00 06 02 78 56 34 12 01 01 01 01 01 01 01 02 02
01 01 05 59 6d ed d1 00
```

Type 4, number 0, confirmed 0, data `68 69 00`:

```
00 06 04 78 56 34 12 01 01 01 01 01 01 01 03 68
69 05 7e 2f 8e fb 00
```

Type 5, number 0, confirmed 1, no data:

```
00 06 05 78 56 34 12 01 01 01 02 01 01 01 05 2c
3a 84 fb 00
```

The last one, in parts:

```
00                 the start
06 05 78 56 34 12  type 5, the connection, and a zero
01 01 01           three zeros: the rest of number
02 01              confirmed: 1, and a zero
01 01              two zeros: the rest of confirmed
05 2c 3a 84 fb     the CRC-32, with no zero after it
00                 the end
```

## Finding packets among text

Text can have any byte but 0 to 31 and 127; of these, only tab, newline, carriage return and
escape are allowed. Bytes from 128 on are text (UTF-8).

What arrives is text until a zero. What follows the zero is a *piece*, which is kept until it
is known what it is. When another zero arrives:

| The piece | What happens |
|---|---|
| is empty | The new zero is the start of a packet, and the piece goes on |
| is all text | A zero was lost: it is handed over as text. A new piece begins |
| is a good packet | It is handed over. What follows is text |
| is anything else | It is damaged, and dropped. A new piece begins, since this zero may be the start of the next packet |

A good packet has groups that end where the piece does, from 0 to 4,224 bytes of data, and the
right CRC-32. Its type isn't looked at.

A piece is given up when it is longer than any packet, or when nothing more arrives for
100 ms, as when a crash cuts a packet in the middle. If it is all text, it is handed over. If
not, it is damaged, and what happens to the text after its last byte that text can't have
depends on the side:

- The PC's side hands it over: it may be the crash report. A few letters of the broken packet
  may come before it.
- The board's side drops it, because there text is keys for kshell.

After that, what arrives is text again. But on the board's side, after a piece that was too long,
all up to the next zero is dropped, and that zero may be the start of a packet. Lost bytes may
have joined two packets, and then this is the rest of the second, where a byte `1c` would open
kshell. If that zero was lost too, 100 ms of silence end the dropping.

One lost byte costs at most one packet. If it is the zero that ends a packet, and another
packet comes right behind, the first one is good, and the second is taken for text: its first
zero was used as the end of the first.

## The connection

The two sides are the PC and the board (or the emulator). The PC opens the connection, and then
both send messages, which arrive once and in order, even if the line damages or loses some.
The board sends nothing before the PC has spoken.

### Types of packets

`number` is 0 where the table doesn't mention it. `confirmed` is how many messages of this
connection the sender of the packet has taken, and 0 in REFUSED.

| Type | Name | From | Contents |
|---|---|---|---|
| 1 | HELLO | PC | data: the version of the protocol, 32 bits, now 3 |
| 2 | WELCOME | board | data: the same version. Answers each HELLO |
| 3 | REFUSED | board | data: the board's version, when the PC's is another |
| 4 | MESSAGE | both | `number`: 0 for the first of the connection, then 1, 2...; data: the message |
| 5 | CONFIRM | both | nothing but `confirmed`. Also the sign of life |
| 6 | STATUS | both | `number`: the message expected next; data: 32 bits, the number of the CHECK that it answers, or 0 when a message was missed |
| 7 | CONTROL | both | `number` says which: 1 CHECK, with its own number from 1 on as data, 32 bits; 2 PAUSE; 3 GOODBYE |

The header, HELLO and REFUSED stay as they are in all versions, so that any two versions can
tell that they differ.

These are ignored, as if they hadn't arrived: a packet of an unknown type, one with a wrong
size of data, and one of another connection, except a HELLO.

### Opening

The PC chooses a random number for the connection, not 0, and every packet has it. It sends a
HELLO each 200 ms, until an answer comes or 5 s have passed. Meanwhile it ignores all but
WELCOME and REFUSED.

```
PC                              board
 | HELLO ---------> (lost)        |
 |                                |
 | HELLO, 200 ms later ---------> | open
 | <--------------------- WELCOME |
 | open                           |
 | MESSAGE 0 -------------------> |
 | <----------- CONFIRM (1 taken) |
```

What the board does with a HELLO:

- Of its version, with another number than the open connection's, or when none is open: a new
  connection. The old one is forgotten, with the messages that nobody had taken.
- With the number of the open connection: only WELCOME again, since the first was lost.
- Of another version: it closes what was open and answers REFUSED.

### Messages

At most 2 messages may be on the way in each direction, not yet confirmed. A message is
confirmed when the receiver takes it, not when it arrives, so a slow receiver slows the sender
down. Any packet confirms, with its field `confirmed`. A CONFIRM is only sent when there is
nothing else to send.

A receiver takes only the message that it expects:

- An earlier one is a repetition, and is ignored.
- A later one means that something was lost. It is ignored too, and the receiver sends a STATUS
  with 0, once, until the expected one arrives. The sender goes back to that message, and sends
  it and all after it again.

```
PC                              board
 | MESSAGE 4 ------> (lost)       |
 | MESSAGE 5 -------------------> | expected 4
 | <------------ STATUS (4, to 0) |
 | MESSAGE 4 -------------------> |
 | MESSAGE 5 -------------------> |
 | <----------- CONFIRM (6 taken) |
```

If the last message is lost, nothing comes after it to show that. The same happens when a CONFIRM
is lost while the sender waits for room. So after 200 ms without news of messages that it sent, the sender asks with a CHECK, and again each 200 ms. News is a
`confirmed` that grew, a STATUS, or a message sent. The receiver answers with a STATUS that has
the number of the CHECK:

```
PC                              board
 | MESSAGE 7 ------> (lost)       |
 |                                |
 | CHECK 1, 200 ms later -------> |
 | <------------ STATUS (7, to 1) |
 | MESSAGE 7 -------------------> |
```

Bytes never overtake each other on the line, so the answer is exact for all that was sent
before the CHECK. The sender goes back only if a message sent before it is missing. If all
arrived, the receiver is just slow, and nothing is sent again. An answer to an older CHECK is
ignored, and so is one that comes after the sender has already gone back.

### Silence and the end

- A side that has sent nothing for 1 s sends a CONFIRM, as a sign of life.
- A side that gets no packet of the connection for 5 s closes it, and sends nothing more.
- GOODBYE closes it at once, on both sides.

Messages that had arrived before the end can still be taken.

### Pause

PAUSE says that its sender will neither read nor write for a while, however long. The board
sends it before kshell opens on the cable. The other side then sends nothing and doesn't count
the silence. Any other packet ends the pause, and all the times count from then.

```
PC                              board
 | <----------------------- PAUSE |
 | MESSAGE 9 (on the way) --> (lost)
 |                                |  kshell is open
 | <--------------------- CONFIRM |  it closed
 | CHECK 1, 200 ms later -------> |
 | <------------ STATUS (9, to 1) |
 | MESSAGE 9 -------------------> |
```

The one packet that a paused side sends is a GOODBYE. Both sides can pause at the same time:
each pause ends by itself, and the side that ends its own says so with one CONFIRM even if the
other is still paused. If that CONFIRM is lost, and the other side's was too, both wait for
ever.

### The order of what is sent

When several packets are due: GOODBYE; HELLO, WELCOME or REFUSED; PAUSE; STATUS; messages;
CHECK; CONFIRM.

## Requests

Each message of the PC is a request, and each message of the board the answer to one. A request
is a [kernel call](calls.md), with what a program would give it. There are two kinds:

- [Calls for resources](#calls-for-resources): files and all else that has a path. Their arguments and results
  are lists of values.
- [`introspect`](#introspect): looks into the drivers and modules, changes their values and runs their actions. It
  has structs.

All begin alike, with little-endian numbers:

| Offset | A request | An answer |
|---|---|---|
| 0 | `number`, 32 bits, chosen by the PC. Not that of a request that is still open | `number`, that of the request |
| 4 | `call`, 32 bits: its number in `kernel/calls.h` | `error`, 32 bits: what the call returned, a number of `kernel/error.h`; 0 is OK |
| 8 | the arguments | the results |

- At most 32 requests may be open, sent and not answered.
- They begin in the order they came, and answers come in any order: one that waits, even for ever, doesn't hold back
  the others.
- A message shorter than 8 bytes gets no answer, only a line in the log.

Nothing comes after `error` when the call wasn't made:

| `error` | |
|---|---|
| `ERROR_BAD_REQUEST` | the arguments are wrong, or 32 requests were already open |
| `ERROR_NO_MEMORY` | there was no memory for the request |
| `ERROR_NOT_SUPPORTED` | the PC can't make this call |

### Calls for resources

The arguments come one after the other with nothing between them, and so do the results. What each call takes and
gives is a letter for each value:

| Letter | On the line |
|---|---|
| `n` | a whole number, 64 bits with a sign. Smaller types and `bool` too. A handle is the number that a program would have |
| `d` | a decimal, 64 bits |
| `t` | a text: its size in bytes, 32 bits, and then the bytes, without a final zero |
| `b` | data: the same, with any bytes |
| `N`, `T` | a list of `n`, or of `t`: how many, 32 bits, and then each |

| Number | Call | Arguments | Results |
|---|---|---|---|
| 5 | [`process_start`](calls.md#call-5-process_start) | `tTTtTNn`: path, `args`, `env`, folder, labels, handles, `ends_with_parent` | `n`: its number |
| 6 | [`stream_open`](stream.md) | `tnn`: path, how, limit | `n`: handle |
| 7 | `stream_close` | `n`: handle | |
| 8 | `stream_read` | `nnn`: handle, size, limit | `b`: data |
| 9 | `stream_read_from` | `nnn`: handle, size, limit | `bnt`: data, `got`, sender |
| 10 | `stream_write` | `nbn`: handle, data, limit | `n`: `written` |
| 11 | `stream_move` | `nnn`: handle, distance, from | `n`: position |
| 14 | [`db_open`](database.md) | `tnn`: path, how, limit | `nn`: handle, `bad_line` |
| 15 | `db_close` | `n`: handle | |
| 16 | `db_undo` | `n`: handle | |
| 17 | `db_get_type` | `nt`: handle, key | `n`: type |
| 18 | `db_get` | `ntn`: handle, key, type | `ndtn`: number, decimal, text, `needed` |
| 19 | `db_get_comment` | `nt`: handle, key | `tn`: text, `needed` |
| 20 | `db_set` | `ntnndt`: handle, key, type, number, decimal, text | |
| 21 | `db_set_comment` | `ntnt`: handle, key, 1 or 0, text. 0 removes it | |
| 22 | `db_remove` | `nt`: handle, key | |
| 23 | `db_move` | `ntntn`: handle, key, handle to, new key, `replace` | |
| 24 | `db_subscribe` | `nt`: handle, key | `n`: handle of a stream |
| 25 | `db_keys_start` | `nt`: handle, key | `n`: listing |
| 26 | `db_keys_next` | `n`: listing | `tnndtn`: name, type, number, decimal, text, `needed` |
| 27 | `db_keys_enter` | `n`: listing | `n`: another listing |
| 28 | `db_keys_end` | `n`: listing | |
| 29 | [`block_open`](block.md) | `tn`: path, how | `n`: handle |
| 30 | `block_close` | `n`: handle | |
| 31 | `block_read` | `nnn`: handle, position, size | `b`: data |
| 32 | `block_write` | `nnb`: handle, position, data | `n`: `written` |
| 33 | `block_size` | `n`: handle | `n`: size |
| 34 | `block_resize` | `nn`: handle, size | |
| 36 | [`res_wait`](calls.md#call-36-res_wait) | `NNn`: handles, what each waits for, limit | `N`: 1 for each that is ready |
| 37 | [`res_flush`](calls.md#call-37-res_flush) | `n`: handle | `n`: `bad_line` |
| 46 | [`file_copy`](calls.md#call-46-file_copy) | `ttn`: from, to, `replace` | |
| 47 | [`file_move`](calls.md#call-47-file_move) | `ttn`: from, to, `replace` | |

- They do what they do for a program, with the same errors, and limits in milliseconds.
- **Wrong arguments**, `ERROR_BAD_REQUEST`: they end early, something is left over, a text has a zero inside, or a
  number doesn't fit the type that the call has in C. A `bool` is 0 or 1.
- **When the call was made** all its results are there, also with an error, since `written` and `got` count then
  too. What wasn't filled in is 0 or empty.
- **At most 4,096 bytes** in one call (`PC_DATA_MAX`). A larger size to read is cut to it, and larger data to write
  doesn't fit in a message.
- `got` is the size of the data. With `ERROR_STREAM_MESSAGE_TOO_LONG` there is no data, and it is the length of the
  message. One of more than 4,096 bytes can't be read by the PC.
- The board does them as the process `pc-link` of [`/proc`](process.md#modules-in-proc). While it isn't there, they
  are `ERROR_NOT_SUPPORTED`.

Databases:

- **A value** is a number (whole, or a `bool`), a decimal and a text. Only the one of its type counts, and the others
  are 0 or empty. The types are the numbers of `DbType` ([database.h](database.md)). One call sets all of them, an
  empty list or object too.
- **Texts** and comments that the PC gets have at most 3,800 bytes (`PC_TEXT_MAX`). A longer one is
  `ERROR_BAD_REQUEST`, and `needed` its size with a final zero. The PC can read the database as text instead, in
  pieces, with `stream_open` or `block_open`. `needed` is also there when the text fits.
- **In a listing** the name and the text share 4,176 bytes: a text of 3,800 comes with a name of up to 376, and the
  longest name of a file, 765, with a text of up to 3,411. After an `ERROR_BAD_REQUEST` with `needed`, `type` says what
  is too long: `DB_TEXT` the text, `DB_NULL` the name. The listing then stays where it was.
- To set, the key and the text must fit in one message: 4,176 bytes for both.

Waiting, programs and copies:

- `res_wait` takes at most 64 handles, and as many `WAIT_READ` or `WAIT_WRITE`. Without any, it only waits.
- `process_start`: `args` begins with the program's name. An empty folder is `/`. Labels and handles are what the
  program inherits, as many of one as of the other. How it ended comes in the
  [`signals`](process.md#signals) of `pc-link`. With `ends_with_parent` it ends with the connection, below.
- A copy is in the [`jobs`](process.md#jobs) of `pc-link`, where it can be cancelled.

What the PC doesn't have is `ERROR_NOT_SUPPORTED`:

| Calls | Why |
|---|---|
| `res_lock`, `res_unlock` | a lock belongs to a thread, and any thread of the board may take a request |
| `block_map`, `block_from_stream`, `memory_more` | they give memory to the program that calls |
| `exit`, `process_replace`, `process_register`, `get_inherited`, `thread_start`, `thread_number` | only for a program about itself |
| `log` | the PC has a log of its own |
| `res_info` | what is at a path is in the listing of its folder |
| `res_give` | only between programs. What one gave can't be opened from the PC either: `ERROR_WRONG_TYPE` |

An example, `stream_open` of a file that doesn't exist. The request, a message of 37 bytes:

```
08 00 00 00                 number 8
06 00 00 00                 call 6, stream_open
09 00 00 00                 t: a text of 9 bytes
2f 74 6d 70 2f 6e 6f 6e 65  "/tmp/none"
00 00 00 00 00 00 00 00     n: how, 0, OPEN_READ
00 00 00 00 00 00 00 00     n: the limit, 0 ms
```

The answer, 16 bytes:

```
08 00 00 00              number 8
13 00 00 00              19, ERROR_FILE_NOT_FOUND
00 00 00 00 00 00 00 00  n: the handle, 0
```

### Calls for tests

How the PC sends one of the [kernel's own tests](emulator.md#how-a-test-runs) and runs it. Their arguments and results are
written as those of the calls for resources, but they need no programs, so they also work after an empty start. No program
has them.

| Call | Number | Arguments | Results |
|---|---|---|---|
| `test_begin` | 1000 | `n` size, `t` build | `t` reason, `n` address |
| `test_write` | 1001 | `n` position, `b` data | |
| `test_run` | 1002 | `t` argument | `t` reason |
| `restart_empty` | 1003 | | |
| `start_rest` | 1004 | | `t` reason |

- `test_begin` takes memory for a test, in place of one that never ran. `build` is the kernel for which it was built.
  `ERROR_OTHER_VERSION`: not this one. The address is where the test will run, for which the PC links it on the Nano.
- `test_write` puts a piece in that memory. Many may be on their way, in any order, once `test_begin` was answered.
- `test_run` loads it and answers when it ends: `ERROR_TEST_FAILED` if a check failed, which the log explains.
- `restart_empty` restarts the computer, and only the PC link starts then. The PC gets a GOODBYE, and no answer.
- `start_rest` starts what an empty start left out. `ERROR_BAD_REQUEST`: it has started already, or a test has come.
- With `ERROR_BAD_REQUEST` the reason, if not empty, says why: another test is running, none was sent, or it can't be
  loaded.

### The end of the connection

When the connection ends, by a goodbye, by silence or because another takes its place, all that the PC had is closed
and ended, as when a program crashes ([`process_forget_all`](process.md#process_forget_all)):

- Requests that haven't begun are forgotten. Nobody gets the answers of the others.
- Calls for resources that wait end at once, and copies are cancelled: no half file stays. Others that are working go
  on to their end, and so do the actions of `introspect`.
- Programs that it started with `ends_with_parent` get "stop", and are ended by force 2 seconds later. The others go
  on, with `parent` 0.
- What wasn't saved in a file opened as text of a database is lost: a PC that ends normally closes its own.

The next PC can connect at once. Its calls for resources wait until all of the old one is closed; `introspect`
doesn't. If requests of the old one still take the 32 places, its first ones wait until one ends.

### introspect

[`introspect`](introspection.md), call 4. A request:

| Offset | Field | |
|---|---|---|
| 0 | `number` | |
| 4 | `call` | 4 |
| 8 | `version` | 32 bits: `INTROSPECTION_VERSION`, now 1 |
| 12 | `operation` | 32 bits: of `introspection.h` |
| 16 | | an `IntrospectionRequest`. What is missing at its end counts as zeros |

After `error`, the answer has the struct of the operation's answer, whole, also with most errors. It has nothing with
`ERROR_OTHER_VERSION`, when `version` isn't the kernel's, nor with the `ERROR_BAD_REQUEST` of an operation that
doesn't exist.

An example, the description of the driver `sound`. The request, a message of 22 bytes:

```
07 00 00 00        number 7
04 00 00 00        call 4, introspect
01 00 00 00        version 1
01 00 00 00        operation 1, INTROSPECTION_PART
73 6f 75 6e 64 00  the field part: "sound". The rest is zeros
```

The answer has 344 bytes:

```
07 00 00 00        number 7
00 00 00 00        OK
73 6f 75 6e 64 00  the field name of IntrospectionPart: "sound"
...                the other 330 bytes of the struct
```

## The module

`pc-link` is a [part](parts.md), with these values, all only to read:

| Value | |
|---|---|
| `connected` | a program on the PC is there |
| `requests` | how many are open now |
| `threads` | how many threads there are to carry them out |
| `answered` | how many were answered since the start |
| `damaged` | broken packets that arrived |
| `resent` | messages to the PC that were sent again |
| `missed` | how many times a message of the PC was found missing |

Its action `restart` restarts the computer. The PC gets a GOODBYE, and no answer. In the
emulator the socket then closes, and a program that connects at once may still reach the old
one, which closes too: it has to try again.

The log says `PC connected`, and `PC gone:` with the reason: `said goodbye`, `silent` or
`another version`.

Text that the PC sends outside the packets is keys. While kshell is closed only Ctrl-\ (the byte
`1c`) counts, and opens it. While kshell is open the link is [paused](#pause): the cable or socket
is kshell's alone, which drops the packets that still arrive.

How it works inside:

- The thread `pc-link` is the only one that uses the `Connection`, in the loop of
  [connection.h](#connectionh). There is no event for bytes that arrive, so it looks for them
  every 10 ms, and every 1 ms until 100 ms after the last ones.
- Threads `pc-link-work` carry out the requests (`requests.c`): four from the start, and one more whenever all are
  busy, up to 32, one for each open request. They stay. Without memory for another, the request waits for a free one.
- `signatures.c` has the letters of each call, also for the PC's side; `values.c` reads and writes the lists;
  `resource-calls.c` finds the function of each call; and these are in `calls-streams.c` (blocks too),
  `calls-databases.c` and `calls-other.c`.
- It is [in `/proc`](process.md#modules-in-proc), usually as `/proc/1`, to have what the PC opens and be the parent of
  what it starts. After an [empty start](emulator.md#how-a-test-runs) it is there only once the rest of the OS has
  started.
- When the PC is gone, the thread `pc-link` ends the waits, and one of the others does the rest: it closes all, waits
  until the calls in progress have returned, and closes what those opened meanwhile.
- Packets go out through the log ([`log_write_packet`](kernel-log.md#log_write_packet)), so
  they never land inside a line. Each waits for the line that is leaving, and for no other.
- The memory of the connection, 75 KB, and of the first five stacks, 80 KB, is taken at the start. Each further
  thread takes 16 KB, for good. Each
  request takes 8.3 KB when it arrives, enough for its answer too, and gives it back before the
  answer goes out.

## pc-link.h

`kernel/pc-link/pc-link.h` starts the module and pauses it.

- [`pc_link_init`](#pc_link_init): registers it
- [`pc_link_start`](#pc_link_start): from then on it answers
- [`pc_link_add_to_proc`](#pc_link_add_to_proc): only after an empty start
- [`pc_link_restart`](#pc_link_restart): restarts the computer
- [`pc_link_pause`, `pc_link_resume`](#pc_link_pause-pc_link_resume): keep it off the cable

### pc_link_init

```c fragment
void pc_link_init(const Action *actions);
```

Registers the part and takes the memory of the connection. Once, before `drivers_start`.
`actions` are more [actions](parts.md#actions) for the part, besides `restart`, in a table that
ends with a row of zeros; or NULL.

### pc_link_start

```c fragment
void pc_link_start(void);
```

Creates the threads. Once, and only when the list of parts no longer changes, so after
`drivers_start`. In an [empty start](emulator.md#how-a-test-runs) it comes before, so the PC must ask for nothing while
the rest of the OS starts.

### pc_link_add_to_proc

```c fragment
void pc_link_add_to_proc(void);
```

Puts the link in `/proc`, so that the PC can use resources. `pc_link_start` does it, except in an empty start, where
it comes before `processes_init`. Again, or still too early, it does nothing.

### pc_link_restart

```c fragment
_Noreturn void pc_link_restart(bool empty);
```

Says goodbye to the PC, for at most 1 s, and calls [`kernel_restart`](system.md#kernel_restart), or
`kernel_restart_empty` if `empty`.

### pc_link_pause, pc_link_resume

```c fragment
void pc_link_pause(void);
void pc_link_resume(void);
```

Only for kshell. After `pc_link_pause` nothing is read from the link. It returns when the PC has
been told, or after 1 s if that isn't possible. Requests that have begun go on, and their
answers wait for `pc_link_resume`.

Before `pc_link_start` they return at once, and the link starts paused if the last one was
`pc_link_pause`. Without `pc_link_init` they do nothing.

## packet.h

`kernel/pc-link/packet.h` builds packets and finds those that arrive. It only calculates: it
allocates nothing, waits for nothing and has no lock, so two threads can't use one reader at
the same time. It uses nothing of the kernel but `crc32.h`, so a program on the PC can be
built with it.

- [`packet_build`](#packet_build): builds one
- [`packet_reader_init`](#packet_reader_init): prepares a reader
- [`packet_reader_add`](#packet_reader_add): gives it the bytes that arrived
- [`packet_reader_quiet`](#packet_reader_quiet): tells it that nothing arrived

`PacketHeader` has the four fields of the contents: `type`, `connection`, `number`,
`confirmed`.

### packet_build

```c fragment
size_t packet_build(const PacketHeader *header,
                    const void *data, size_t size,
                    uint8_t to[PACKET_SIZE_MAX]);
```

Writes a whole packet, with its two zeros, in `to`, and returns its size. With more data than
`PACKET_DATA_MAX` (4,224 bytes) it writes nothing and returns 0. `data` may be NULL when
`size` is 0.

### packet_reader_init

```c fragment
typedef struct {
    void (*packet)(void *context, const PacketHeader *header,
                   const void *data, size_t size);
    void (*text)(void *context, const char *text, size_t size);
    bool saves_text;
} PacketReaderUser;

void packet_reader_init(PacketReader *r,
                        const PacketReaderUser *user,
                        void *context);
```

Prepares a reader. The caller allocates the `PacketReader`, about 4.3 KB, and keeps `user`
where it is while the reader is used.

- `packet`, `text`: called with each good packet and each stretch of text, in the order they
  arrived, during the two calls below. What they get is only valid during the call. The data
  isn't aligned. A stretch may be a part of a line, or of a character.
- `saves_text`: whether the text after a broken packet is handed over: `true` for the PC's
  side. With `false`, what follows a piece that was too long is dropped too, up to the next zero.
- `context`: given to both.

The field `damaged` of the reader counts the broken packets.

### packet_reader_add

```c fragment
void packet_reader_add(PacketReader *r, const void *bytes,
                       size_t size, uint64_t now_us);
```

Gives the reader the bytes that arrived, as many or as few as there are. `now_us` is the
present time in microseconds, from any clock that never goes back.

However long it is since the last call, a packet goes on: a busy PC may read late what arrived
without a pause.

### packet_reader_quiet

```c fragment
void packet_reader_quiet(PacketReader *r, uint64_t now_us);
```

Tells the reader that nothing more had arrived by `now_us`. Only here is a piece given up for
silence, 100 ms (`PACKET_QUIET_US`) after the last bytes, and only here does silence end the dropping after a piece
that was too long. Until it is called, text that follows a lone zero is not handed over.

## connection.h

`kernel/pc-link/connection.h` is one side of a [connection](#the-connection). Like `packet.h`,
it only calculates, and a program on the PC can be built with it. It has no lock: its caller
makes sure that two threads never use the same `Connection` at once.

- [`connection_init`](#connection_init): prepares a side
- [`connection_open`](#connection_open), [`connection_close`](#connection_close): begin and end
- [`connection_received`](#connection_received): gives it the bytes that arrived
- [`connection_next`](#connection_next): the next packet to write
- [`connection_wait_ms`](#connection_wait_ms): how long the caller may wait
- [`connection_send`](#connection_send): sends a message
- [`connection_message`, `connection_taken`](#connection_message-connection_taken): the messages
  that arrived
- [`connection_pause`, `connection_resume`](#connection_pause-connection_resume): the pause

The caller allocates the `Connection`, about 26 KB, and may read these fields of it:

| Field | |
|---|---|
| `state` | `CONNECTION_CLOSED`, `CONNECTION_OPENING` (only the PC, until the board answers), `CONNECTION_OPEN` or `CONNECTION_PAUSED`, by either side |
| `end` | Why it is closed: `CONNECTION_NEVER_OPENED`, `CONNECTION_SAID_GOODBYE` (either side), `CONNECTION_SILENT` or `CONNECTION_OTHER_VERSION` |
| `other_version` | The other side's version, in the last case |
| `id` | The number of the last connection. When it changes on the board, a new PC program took the place of the old |
| `resent` | How many messages were sent again, since `connection_init` |
| `missed` | How many times a message of the other side was found missing, since then too |

The caller's loop, where `line_read` and `line_write` stand for a cable or a socket:

```c fragment
for (;;) {
    size = line_read(bytes, sizeof bytes,
                     connection_wait_ms(c, time_now_us()));
    /* Also with 0 bytes. */
    connection_received(c, bytes, size, time_now_us());

    while (connection_message(c, &message, &message_size)) {
        use(message, message_size);
        connection_taken(c);
    }
    while ((size = connection_next(c, &packet, time_now_us())) > 0)
        line_write(packet, size);
}
```

If another thread calls `connection_send` or another function that gives something to send, it
must also wake this loop.

### connection_init

```c fragment
void connection_init(Connection *c, ConnectionSide side,
                     void (*text)(void *context,
                                  const char *text, size_t size),
                     void *context);
```

Prepares a side, `CONNECTION_PC` or `CONNECTION_BOARD`, closed. `text` gets what arrives
outside the packets, during `connection_received`, whatever the state, with `context`.

### connection_open

```c fragment
void connection_open(Connection *c, uint32_t id, uint64_t now_us);
```

Only for the PC's side. Begins a connection and forgets an earlier one, without a goodbye. `id`
is a random number, not 0. The state is `CONNECTION_OPENING` until the board answers. The
board's side opens by itself.

In all functions `now_us` is the present time in microseconds, from any clock that never goes
back.

### connection_close

```c fragment
void connection_close(Connection *c);
```

Closes it. The next packet of `connection_next` is the goodbye. Messages that weren't confirmed
may be lost. Does nothing if it is closed.

### connection_received

```c fragment
void connection_received(Connection *c, const void *bytes,
                         size_t size, uint64_t now_us);
```

Gives it the bytes that arrived, as many or as few as there are. With `size` 0 it says that
nothing had arrived by now, and only then is the silence judged. So a caller that comes late
to read what had arrived doesn't lose the connection, and one with nothing to give must call it
too.

### connection_next

```c fragment
size_t connection_next(Connection *c, const void **bytes,
                       uint64_t now_us);
```

Gives the next packet to write, whole, and its size, or 0 when there is nothing to send now.
The packet is valid until the next call. It counts as sent.

### connection_wait_ms

```c fragment
uint32_t connection_wait_ms(const Connection *c, uint64_t now_us);
```

The most time that the caller may wait before it calls `connection_received` and
`connection_next` again, if nothing arrives and nothing is sent. Never more than 1,000 ms.

### connection_send

```c fragment
bool connection_send(Connection *c, const void *data,
                     size_t size);
```

Copies a message, of 0 to `PACKET_DATA_MAX` bytes (4,224), to be sent. Works during a pause
too. Returns false if the connection isn't open, if 2 messages (`CONNECTION_MESSAGES`) are
waiting to be confirmed, or if it is too large.

### connection_message, connection_taken

```c fragment
bool connection_message(const Connection *c, const void **data,
                        size_t *size);
void connection_taken(Connection *c);
```

`connection_message` gives the oldest message that arrived, or returns false. It stays the same
until `connection_taken`, which confirms it, or until another connection opens. A caller that
releases its lock between the two compares `id` before it calls `connection_taken`.

### connection_pause, connection_resume

```c fragment
void connection_pause(Connection *c);
void connection_resume(Connection *c, uint64_t now_us);
```

After `connection_pause` the pause is the next packet, and then `connection_next` gives nothing
but a goodbye until `connection_resume`. This holds also when no connection is open: a PC
program that comes during the pause is answered after it. `connection_open` ends the pause of
the PC's side.

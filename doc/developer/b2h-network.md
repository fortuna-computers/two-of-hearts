# b2h-network.h

The network: connecting to other computers, serving a port, the addresses of a name, and UDP
(`library/base2h/network.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`. What is below it, and can also be used by path: [Network connections](../internals/net.md).

- [What holds for all](#what-holds-for-all)
- [Functions](#functions)
- [Examples](#examples)

## What holds for all

**Addresses.** A parameter `address` is a name, such as `example.com`, or an address in numbers, such as `10.0.0.5` or
`::1`. `localhost` and `127.0.0.1` are this computer, and work without a network. One that is written wrongly is
`ERROR_BAD_REQUEST`. An address in a struct is always in numbers, and an IPv6 one has no brackets:

```c fragment
typedef struct {
    char address[46]; /* "10.0.0.5" */
    uint16_t port;
} B2hAddress;
```

The network's drivers don't reach IPv6 addresses yet: `ERROR_NOT_SUPPORTED`.

**Limits.** `limit_ms` is how long a function may wait: 0 only tries, `FOREVER` has no limit. When it passes, it is
`ERROR_TIME_LIMIT`. If the program has a function for its signals, a message ends the wait with `ERROR_INTERRUPTED`.

**Errors** are the kernel's [`Error`](../internals/net.md#errors). After one, what was to be opened is NULL, and nothing is left
of it. `ERROR_NETWORK_NONE`: no network is connected.

**Waiting for several things.** A connection, a server and a UDP port have a handle, for
[`res2h_wait`](res2h.md#res2h_wait). It is good until they are closed.

**How many.** The whole computer has room for 32 connections, servers and UDP ports together. One more is
`ERROR_NO_MEMORY`.

**Threads.** Several may use the same connection, server or UDP port, but it is closed only when no other uses it.

## Functions

- [b2h_network_connect](#b2h_network_connect), [b2h_network_connect_start](#b2h_network_connect_start)
- [b2h_network_send](#b2h_network_send), [b2h_network_receive](#b2h_network_receive)
- [b2h_network_info](#b2h_network_info), [b2h_network_set_option](#b2h_network_set_option)
- [b2h_network_end_sending](#b2h_network_end_sending), [b2h_network_close](#b2h_network_close)
- [b2h_network_serve](#b2h_network_serve), [b2h_network_visitor](#b2h_network_visitor),
  [b2h_network_serve_end](#b2h_network_serve_end)
- [b2h_network_take](#b2h_network_take)
- [b2h_network_addresses](#b2h_network_addresses)
- [b2h_udp_open](#b2h_udp_open), [b2h_udp_send](#b2h_udp_send), [b2h_udp_receive](#b2h_udp_receive),
  [b2h_udp_close](#b2h_udp_close)
- [b2h_network_handle, b2h_network_serve_handle, b2h_udp_handle](#b2h_network_handle-b2h_network_serve_handle-b2h_udp_handle)

## b2h_network_connect

### Synopsis

```c fragment
Error b2h_network_connect(const char *address, uint16_t port,
                          B2hConnection **connection, uint32_t limit_ms);
```

### Description

Connects by TCP, and returns once the other side has answered. If a name has several addresses, they are tried one after
the other. The connection ends with `b2h_network_close`, or with the program.

### Return value

`OK`, and `*connection`. `ERROR_NETWORK_REFUSED`: nobody has that port there. `ERROR_NETWORK_NOT_FOUND`: no such name.
`ERROR_NETWORK_UNREACHABLE`. `ERROR_TIME_LIMIT`: also after 30 s, when the kernel gives up, whatever the limit is.

## b2h_network_connect_start

### Synopsis

```c fragment
Error b2h_network_connect_start(const char *address, uint16_t port,
                                B2hConnection **connection);
```

### Description

The same, without waiting. Sending and receiving wait until it is connected. To know when that is, wait for its handle
with `WAIT_WRITE`, and then ask `b2h_network_info`.

### Return value

`OK`, which doesn't say that it will connect. If it fails later, sending and receiving give the reason.

## b2h_network_send

### Synopsis

```c fragment
Error b2h_network_send(B2hConnection *connection, const void *from,
                       size_t size, size_t *sent, uint32_t limit_ms);
```

### Description

Sends, and returns when all of it is on its way, not when it has arrived. `*sent` is how much is, also after an error: if
the limit passes, go on from there. `sent` can be NULL.

### Return value

`OK`. `ERROR_NETWORK_CONNECTION_LOST`. `ERROR_BAD_REQUEST` after `b2h_network_end_sending`.

## b2h_network_receive

### Synopsis

```c fragment
Error b2h_network_receive(B2hConnection *connection, void *to,
                          size_t size, size_t *got, uint32_t limit_ms);
```

### Description

Waits for the first byte, and gives what has arrived, at most `size`. What was sent at once may come in pieces. `got` can be
NULL.

### Return value

`OK`. `ERROR_STREAM_END`: the other side sends nothing more, and all was read. `ERROR_NETWORK_CONNECTION_LOST`.

## b2h_network_info

### Synopsis

```c fragment
Error b2h_network_info(B2hConnection *connection,
                       B2hConnectionInfo *info);
```

```c fragment
typedef enum { B2H_CONNECTING, B2H_OPEN, B2H_ENDED,
               B2H_FAILED } B2hConnectionState;

typedef struct {
    B2hConnectionState state;
    Error error;            /* of B2H_FAILED; else OK */
    B2hAddress here, there; /* "" and 0 while not known */
} B2hConnectionInfo;
```

### Description

How a connection is, and its two addresses: `here` is this computer's, `there` the other side's, or the one that is being
tried. A connection whose other side has only ended its sending is still `B2H_OPEN`. `B2H_ENDED`: somebody removed it from
[`/net/tcp/connections`](../internals/net.md#the-connections-that-there-are).

### Return value

`OK`, also if the connection failed.

## b2h_network_set_option

### Synopsis

```c fragment
Error b2h_network_set_option(B2hConnection *connection,
                             B2hNetworkOption option, bool on);
```

### Description

Both are off at first, and can be changed at any time:

- `B2H_KEEPALIVE`: asks a silent other side, now and then, whether it is still there.
- `B2H_NO_DELAY`: sends small pieces at once, without waiting for more.

### Return value

`OK`. `ERROR_GONE`: somebody removed the connection.

## b2h_network_end_sending

### Synopsis

```c fragment
Error b2h_network_end_sending(B2hConnection *connection);
```

### Description

Tells the other side that nothing more comes: it reads the end, and can go on sending. Called again, it does nothing.

### Return value

`OK`. `ERROR_GONE`: somebody removed the connection.

## b2h_network_close

### Synopsis

```c fragment
void b2h_network_close(B2hConnection *connection);
```

### Description

Ends the connection. NULL does nothing.

## b2h_network_serve

### Synopsis

```c fragment
Error b2h_network_serve(const char *address, uint16_t port,
                        B2hServer **server);
```

### Description

Serves a port by TCP. `address` is the one of this computer where it is reached, in numbers or `localhost`; NULL is all of
them. With `localhost` only programs of this computer reach it.

### Return value

`OK`, and `*server`. `ERROR_NETWORK_PORT_IN_USE`: a port has one server, also at different addresses. `ERROR_BAD_REQUEST`:
port 0, a name, or an address that isn't this computer's.

### Notes

The emulator adds 8000 to ports [below 1024](../internals/emulator.md#network).

## b2h_network_visitor

### Synopsis

```c fragment
Error b2h_network_visitor(B2hServer *server, B2hConnection **visitor,
                          uint32_t limit_ms);
```

### Description

Waits for the next one that connects to the server, and gives its connection, which is closed as any other with
`b2h_network_close`. Who it is: `there` of `b2h_network_info`.

One that left meanwhile still comes, with what it had sent. One that isn't taken within 30 s is closed by the kernel, and
doesn't come, nor does one that another program took.

### Return value

`OK`, and `*visitor`. `ERROR_TIME_LIMIT`: nobody came. `ERROR_GONE`: somebody removed the server.

## b2h_network_serve_end

### Synopsis

```c fragment
void b2h_network_serve_end(B2hServer *server);
```

### Description

Frees the port. The visitors that were taken stay; the others are closed. NULL does nothing.

## b2h_network_take

### Synopsis

```c fragment
Error b2h_network_take(const char *path, B2hConnection **connection);
```

### Description

Takes a connection or a visitor that another program gave with [`res2h_give`](res2h.md#res2h_give), at that path. It is
then used and closed as any other. The giver closes its own with `b2h_network_close`, which closes only its own.

A server that hands its visitors to a worker that already runs, here program 20:

```c fragment
/* The server */
b2h_network_visitor(server, &visitor, FOREVER);
res2h_give(b2h_network_handle(visitor), "/proc/20/shared/visitor1");
b2h_network_close(visitor);
b2h_message_send(to_worker, "/proc/20/shared/visitor1",
                 strlen("/proc/20/shared/visitor1"), FOREVER);

/* The worker */
b2h_message_receive(from_server, path, sizeof path - 1, &got, NULL, FOREVER);
path[got] = '\0';
b2h_network_take(path, &visitor);
```

### Return value

`OK`, and `*connection`. After an error it is NULL.

- `ERROR_FILE_NOT_FOUND`: nothing is there, or somebody took it already.
- `ERROR_WRONG_TYPE`: what was there isn't such a connection. A stream, such as a file, or a connection that was opened
  by a short path such as `/net/tcp/example.com:80`, was taken, and is closed. A block or a database stays.
- `ERROR_FILE_READ_ONLY`: the giver could only read it, such as a server. It stays.

## b2h_network_addresses

### Synopsis

```c fragment
Error b2h_network_addresses(const char *name, B2hAddress *list, int most,
                            int *count, uint32_t limit_ms);
```

### Description

Puts in `list` the addresses of a name, IPv4 first, each with port 0. `*count` is how many, at most `most`. An
address in numbers is given back as it is, without asking anybody.

To connect it isn't needed: `b2h_network_connect` takes a name. It is for UDP, or to show them.

### Return value

`OK`. `ERROR_NETWORK_NOT_FOUND`: no such name. After an error, `*count` is 0 unless a part was read.

## b2h_udp_open

### Synopsis

```c fragment
Error b2h_udp_open(uint16_t port, B2hUdp **udp);
```

### Description

Opens a port to send and receive single messages by UDP. Each arrives whole or not at all, perhaps twice or in
another order, and nobody is told. Port 0 is any free one, for who only asks: the other side learns it with the message.

### Return value

`OK`, and `*udp`. `ERROR_NETWORK_PORT_IN_USE`.

### Notes

Each takes 64 KB of memory while it is open, for the largest message.

## b2h_udp_send

### Synopsis

```c fragment
Error b2h_udp_send(B2hUdp *udp, const B2hAddress *to, const void *from,
                   size_t size, uint32_t limit_ms);
```

### Description

Sends one message, of 0 to 65,507 bytes. Over 1,472 it travels in pieces, and is lost if one of them is. The address is in
numbers: for a name, ask `b2h_network_addresses` first. It waits only while there is no room to send.

The way to the last address stays open, so several messages to the same one cost less.

### Return value

`OK`, which doesn't say that it arrived. `ERROR_BAD_REQUEST`: too long, a name, or port 0. `ERROR_NETWORK_UNREACHABLE`.

### Notes

Two threads that send through the same port take turns. The limit counts for the turn, and again for the sending.

## b2h_udp_receive

### Synopsis

```c fragment
Error b2h_udp_receive(B2hUdp *udp, B2hAddress *sender, void *to,
                      size_t size, size_t *got, uint32_t limit_ms);
```

### Description

Waits for a message, and gives it with its sender, to which `b2h_udp_send` can answer. `sender` and `got` can be NULL.

### Return value

`OK`. `ERROR_STREAM_MESSAGE_TOO_LONG`: it doesn't fit in `size`. It stays, and `*got` is its length.

## b2h_udp_close

### Synopsis

```c fragment
void b2h_udp_close(B2hUdp *udp);
```

### Description

Frees the port and its memory. NULL does nothing.

## b2h_network_handle, b2h_network_serve_handle, b2h_udp_handle

### Synopsis

```c fragment
Handle *b2h_network_handle(B2hConnection *connection);
Handle *b2h_network_serve_handle(B2hServer *server);
Handle *b2h_udp_handle(B2hUdp *udp);
```

### Description

For [`res2h_wait`](res2h.md#res2h_wait), to wait for several things at once:

| | `WAIT_READ` | `WAIT_WRITE` |
|---|---|---|
| Connection | something to receive, the end or an error | connected, with room to send, or an error |
| Server | a visitor | |
| UDP | a message | |

## Examples

Gets the page of a computer, and writes it in its output:

```c
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define LIMIT_MS 10000

int main(void)
{
    static const char question[] =
        "GET / HTTP/1.0\r\nHost: example.com\r\n\r\n";
    char piece[512];
    size_t got;
    B2hConnection *c;
    Error e = b2h_network_connect("example.com", 80, &c, LIMIT_MS);

    if (e != OK)
        return 1;
    e = b2h_network_send(c, question, strlen(question), NULL, LIMIT_MS);
    while (e == OK) {
        e = b2h_network_receive(c, piece, sizeof piece, &got, LIMIT_MS);
        if (e == OK)
            res2h_stream_write(b2h_program_output(), piece, got, NULL,
                               FOREVER);
    }
    b2h_network_close(c);
    return e == ERROR_STREAM_END ? 0 : 1;
}
```

Sends back each UDP message that comes to port 5000:

```c
#include "base2h/base2h.h"

int main(void)
{
    static char message[1472];
    B2hAddress sender;
    B2hUdp *udp;
    size_t got;

    if (b2h_udp_open(5000, &udp) != OK)
        return 1;
    while (b2h_udp_receive(udp, &sender, message, sizeof message, &got,
                           FOREVER) == OK)
        b2h_udp_send(udp, &sender, message, got, 1000);
    b2h_udp_close(udp);
    return 0;
}
```

`test/programs/try-network.c` is a larger one: it serves a page to a browser, and gets one. `test/programs/try-give.c`
is a server that gives its visitors to a worker.

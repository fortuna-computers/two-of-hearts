# The emulator's network: TCP and UDP (6.6c1)

**Goal:** the driver `network` carries real TCP and UDP through Linux's sockets. Names, ping, interfaces and the cable are 6.6c2; until then those calls answer `ERROR_NOT_SUPPORTED` (left NULL), and the connection is always there.

**Decisions:** `modules/kernel/drivers.md` "The emulator's other devices (6.6)". `network.h` doesn't change.

Read first: `doc/internals/drivers.md` "Writing a driver" and "network.h" (all); `platform/pc/screen.c` for a driver with a thread.

## The driver: `platform/pc/network.c`

In `pc.h`: `extern NetworkDriver network_driver;` (device `PC network`) and `void network_init(unsigned port_offset);`.

**Connections.** A list of `NetworkConnection`: number (grows, never reused), kind (TCP, server, UDP), `fd`, `owner`, the port asked for, and the flags `connecting`, `wants_room`, `failed` (an error) and `failed_told`. At most 32 (`ERROR_NO_MEMORY`; so are `EMFILE`, `ENFILE`, `ENOBUFS`, `ENOMEM`). All sockets are `SOCK_NONBLOCK | SOCK_CLOEXEC`.

**One lock**, for the list and everything else, held during the calls and also the events (a module never holds a lock of its own during a call: `doc/internals/drivers.md` "driver_retry"). So "no event after `close` returns" and "`out` is filled in before any event" hold by themselves: fill `*out` before unlocking.

**One thread** waits in `epoll_wait`, without the lock, then takes it for each event. The event's data is the connection's number, looked up in the list: not there means it was closed meanwhile. An `eventfd` in the same `epoll` wakes the thread for `stop`.

**Events.** Each socket is added once, after its `connect`, `listen` or `bind`, with `EPOLLIN | EPOLLOUT | EPOLLRDHUP | EPOLLET`. Tried on 2026-12-25: this gives the present state at once, and then one event for each new arrival, also without a read in between; a refused connection gives `EPOLLERR` with the reason in `SO_ERROR`. (Added before `connect`, it would give a false `EPOLLHUP`.)
- TCP, connecting: `SO_ERROR` 0 with `EPOLLOUT` is `connected_event`, and then the rest below; an error is `failed_event`.
- TCP, open: `EPOLLIN` or `EPOLLRDHUP` is `data_event`; `EPOLLOUT` is `room_event`, only with `wants_room`, which `send` sets when it answers "try later"; `EPOLLERR` is `failed_event`. `EPOLLHUP` without an error is only "both sides ended": `data_event`.
- Server: `visitor_event`. UDP: as TCP open, but an error is read from `SO_ERROR` and ignored.
- `failed_event` comes once. If `send` or `receive` found the error first, they note it in `failed`, since reading `SO_ERROR` clears it. Once `failed`, both answer `ERROR_NETWORK_CONNECTION_LOST`.

**Errors.** `ECONNREFUSED`: `REFUSED`. `ENETUNREACH`, `EHOSTUNREACH`, `ENETDOWN`, and `ETIMEDOUT` while connecting: `UNREACHABLE`. `EADDRINUSE`: `PORT_IN_USE`. `EAGAIN`: `TRY_LATER`. `EINTR`: again. Anything that breaks an open connection (`ECONNRESET`, `EPIPE`, `ETIMEDOUT`): `CONNECTION_LOST`. `EMSGSIZE`: `BAD_REQUEST`. `EACCES` on a port: a log line with the port, `NOT_SUPPORTED`. Others: a log line with the call and Linux's reason, `ERROR_BAD_REQUEST`. A `connect` that fails at once returns the error, with no event and no connection.

**Calls**, where they aren't obvious:
- IPv6 addresses: `ERROR_NOT_SUPPORTED`. Connecting or sending to port 0: `ERROR_BAD_REQUEST`.
- `connect`, `send`, `receive`, `accept` on another kind of connection: `ERROR_BAD_REQUEST`.
- `send`: `MSG_NOSIGNAL`. Size 0 is OK with 0, also in `receive`, without asking Linux. While connecting: `TRY_LATER`.
- `serve`: `SO_REUSEADDR`, all addresses, a queue of 16. `accept`: `accept4`; `ECONNABORTED` tries the next.
- `open_udp`: `SO_BROADCAST`, no `SO_REUSEADDR`. `receive_from`: `MSG_TRUNC`, so that `got` is the real size. An empty message is OK with `got` 0.
- `end_sending`: `shutdown(SHUT_WR)`; repeated, OK.
- `close`: Linux drops what is still to be sent if there is unread data, and `network.h` promises to send it. So `shutdown(SHUT_WR)`, read away what is there, then `close`. For data that arrives even later nothing can be done; say so in a comment.
- `NETWORK_KEEPALIVE` and `NETWORK_NO_DELAY`: `SO_KEEPALIVE` and `TCP_NODELAY`. Values other than 0 and 1, or an option on UDP or a server: `ERROR_BAD_REQUEST`.

**Port offset** (8000 unless `--port-offset`): a real port is the asked one plus the offset if that is 1 to 1023.
- `serve` and `open_udp`: always, with a log line: `port 80 is port 8080 of the PC`.
- `connect` and `send_to`: only to `127.x.x.x`.
- `local_address` gives the port asked for, also for the connections a server accepted (its server's). With port 0, or an outgoing TCP, the real one.
- `receive_from` and `accept`: a sender at `127.x.x.x` whose port is the real port of one of our own connections is shown with the port that one asked for. So the answer of a UDP server on port 53 comes from 53.
- The option accepts 0 (none) and 1,023 to 64,512; others end with status 2.

**`stop`**: ends the thread, closes all connections and frees them, without events (the device goes away). `start` begins with none.

Split the file if it passes about 500 lines: sockets and errors in one, the list and the thread in another.

## Steps

1. `network.c`, `pc.h`, `drivers.c` (at the end), `main.c` with `--port-offset N`, `Makefile` (`make run PORT_OFFSET=N`, the test).
2. Tests; `make test`, `make test-threads`.
3. Documents, same commit: `doc/internals/emulator.md` (options, first paragraph, a section "Network": what is reachable from outside, the offset with an example, several emulators with the same port, 8080 and 80 are the same port); Code map.

## Tests

`test/pc/network.c`: only `127.0.0.1`, so it works without a network. The driver on one side, and the driver or plain Linux sockets on the other. Tests run all at once: use port 0 or free ports, and a random offset (`network_init`) where a port below 1024 is needed.
- TCP both ways, 1 MB each, with the loop of the `doc` page; `end_sending`, then the other side still sends; `got` 0 at the end; the order connected, then data.
- A full connection: `TRY_LATER`, then a `room_event` after the other side reads.
- Refused; a server that closes with an error (`SO_LINGER` 0): one `failed_event`, `CONNECTION_LOST`, then `close` works.
- `close` with unread data: the other side still gets everything that was sent.
- Port in use; the same port again right after a server with an open connection was closed.
- `accept` with nobody; three visitors, each with its owner and address.
- UDP: a message of 0, 1 and 1,400 bytes; one cut, with its real size; `TRY_LATER`; port 0 and `local_address`; sending to a closed port does no harm.
- Offset: serve 80 and connect to 80, from the driver and from Linux at the real port; `local_address` says 80; UDP server on 53 answers from 53.
- 33 connections: the last is `ERROR_NO_MEMORY`; after a close there is room.
- 200 times: connect and close at once, while the other side sends; no event for a closed owner.
- `driver_restart` with open connections: the other side sees the end; the device comes back and works.
- Wrong uses: IPv6, port 0, option on UDP, value 2, `send` on a server.

`test/pc/emulator.sh`: `--port-offset` with `5`, `70000` and `x` ends with status 2.

## Open

The limit of 32 (OPEN_QUESTIONS).

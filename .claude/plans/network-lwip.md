# Nano: the driver `network`, TCP and UDP (5.10b)

Goal: `kernel/devices/network.h` works on the Nano for TCP and UDP, over lwIP, tested inside the board on `127.0.0.1`. No Wi-Fi or Ethernet yet. After 3.7a2.

## Go on from the first try (2026-12-28)

The first session finished the driver, its tests and its documents, but with it the board's test `sd` failed every time: the C6 stops answering. Don't start over: `git merge --squash skipped/5.10b` (a local branch on the Raspberry Pi, older than `master`: keep both sides of a conflict). The branch already deletes this plan and moves the task's row: keep both here until the task is really done. Its report is in `.claude/QUEUE_REPORT.md`, "5.10b": read it first.

Only the cause is left to find. In this order, `sd` 5 times for each build:

1. Without `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`, which the plan didn't ask for.
2. Without the other new lwIP options, one group at a time.
3. The internal memory that the test build leaves for the C6's link (task 5.12: `SDIO RX staging alloc failed`).

- `sd` is also near its limit of 30 s on `master`. A run that only passes that limit, without the C6's error, isn't this problem. The limit itself is Andre's question: don't change it.
- If the cure needs smaller buffers for lwIP (without that option its data goes to the internal RAM, about 105 KB for one full connection), or a change of design, skip with the measurements. Never commit with `sd` failing.

Nobody needs to be at the board.

Decisions: `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)". Behavior: `doc/internals/drivers.md` "network.h". Where that leaves something open, do as the emulator (`platform/pc/network.c`, `network-thread.c`; "The emulator's TCP and UDP as built").

lwIP facts below were read in IDF 6.1's source; nothing was tried.

## Files

- `platform/nano/network.c`: the driver's struct, start and stop, the list of connections, what all kinds share, errors, values.
- `platform/nano/network-tcp.c`, `network-udp.c`: the calls and lwIP's callbacks of each.
- `platform/nano/network_internal.h`: for these and 5.10c's.

`drivers.c` lists `&network_driver`. `NANO_REQUIRES` gets `lwip`, `esp_netif`, `esp_event`.

## sdkconfig.defaults

- From `bringup/wifi/sdkconfig.defaults`, with its reasons: all the `CONFIG_LWIP_*` lines. `CONFIG_LWIP_TCPIP_CORE_LOCKING=y` is what the code below stands on.
- `CONFIG_LWIP_CHECK_THREAD_SAFETY=y`: lwIP asserts when it is called without its lock.
- `CONFIG_LWIP_LOOPBACK_MAX_PBUFS=0`: no limit. With 8, `127.0.0.1` loses packets.
- `CONFIG_LWIP_MAX_ACTIVE_TCP=64`, `CONFIG_LWIP_MAX_LISTENING_TCP=32`, `CONFIG_LWIP_MAX_UDP_PCBS=40`: above our 32, since visitors not yet accepted, DHCP and DNS count too.

Check in the generated `sdkconfig` that they took.

## Locks and events

- No thread of our own: lwIP's callbacks are the events' thread.
- Two locks, always in this order: lwIP's (`LOCK_TCPIP_CORE`), then `network_lock`. A call takes both. A callback already runs with lwIP's, and takes only ours. `network_lock` is there for the part's values and for start and stop.
- Both are held during events, which the rules allow (`drivers.md` "Writing a driver"). So a call returns with `out` filled in before any event for it, and nothing comes after `close`.
- Nothing slow and no `esp_netif` call with `network_lock` held: `esp_netif` takes lwIP's lock itself.
- A callback that frees its own `tcp_pcb` must return `ERR_ABRT`. Avoid the case: our callbacks never close or abort.

## TCP

One `NetworkConnection` per connection, with the `tcp_pcb`, which is NULL once lwIP has freed it.

- **connect**: `tcp_new_ip_type(IPADDR_TYPE_V4)`, callbacks, `tcp_connect`. `ERR_RTE`: `ERROR_NETWORK_UNREACHABLE`.
- **Receiving**: the callback chains the `pbuf`s to the connection's queue and doesn't call `tcp_recved`. `receive` copies from the queue, then calls `tcp_recved` with what was taken: that is how a slow program slows the other side. The callback with no `pbuf` is the other side's end: `OK` with `got` 0 once the queue is empty.
- **data_event** only for the first data and after a `receive` that answered `ERROR_NETWORK_TRY_LATER`.
- **Sending**: `tcp_write` with `TCP_WRITE_FLAG_COPY`, at most `tcp_sndbuf`, then `tcp_output`. No room, or `ERR_MEM`: `ERROR_NETWORK_TRY_LATER`. **room_event** comes from the `sent` callback, and from `poll` (every second) too, because after an `ERR_MEM` with nothing on its way `sent` never comes.
- **err callback**: the `tcp_pcb` is already freed. While connecting, `ERR_RST` is `ERROR_NETWORK_REFUSED` and anything else `ERROR_NETWORK_UNREACHABLE`; later, `ERROR_NETWORK_CONNECTION_LOST`.
- **end_sending**: `tcp_shutdown(pcb, 0, 1)`; while connecting it is noted and done in the connected callback.
- **close**: remove the callbacks first, free the queue, then `tcp_close_ext(pcb, 0)`: plain `tcp_close` resets the connection when there is unread data, and what was still to be sent would be lost. If it fails, `tcp_abort`.
- **serve**: `SOF_REUSEADDR`, `tcp_bind`, `tcp_listen_with_backlog_and_err` with 16. `ERR_USE` from either: `ERROR_NETWORK_PORT_IN_USE`.
- **Visitors**: the accept callback puts the new connection in the server's own list, with `tcp_backlog_delayed`, and sends `visitor_event`. It isn't one of the 32 yet. Its callbacks are set at once, because data may arrive before `accept`; if it breaks before that, it just leaves the list. `accept` moves it to the list of connections, calls `tcp_backlog_accepted`, and sends `data_event` if something is waiting. With 32 in use: `ERROR_NO_MEMORY`, and the visitor stays. Closing the server aborts those waiting.

## UDP

- `udp_new_ip_type`, `SOF_BROADCAST`, `udp_bind` (without `SOF_REUSEADDR`), `udp_recv`.
- The callback queues whole messages, at most 32 and 64 KB for each port; more are thrown away and counted.
- `send_to`: a `pbuf` with a copy, `udp_sendto`. A message above 65,507 bytes is `ERROR_BAD_REQUEST`.

## Common

- 32 connections, servers and UDP ports: `NETWORK_CONNECTIONS`, as in the emulator.
- Options: `SOF_KEEPALIVE`, `tcp_nagle_disable`. Local address: from the `pcb`.
- `v6`: `ERROR_NOT_SUPPORTED`.
- `start`: `esp_event_loop_create_default` and `esp_netif_init`, once per run of the computer, because lwIP can't be stopped; then the device, "Nano network". `stop` drops all connections, with a reset.
- Values: the list `connections`, with the emulator's names, and `messages_lost` (UDP).
- The calls of 5.10c answer `ERROR_NOT_SUPPORTED` until then: leave them NULL.

## Steps

1. The build with lwIP, start and stop. Note the sizes of the program and of the free internal RAM before and after, in `drivers.md`'s decision entry.
2. TCP, with its tests. 3. UDP, with its tests. 4. All of the board's tests, and `make test-all`.

## Tests

`test/pc/network.c` becomes two files:

- `test/kernel/network.c`: the cases that use only the driver, for both. In `test/tests.txt`: `network`, `fresh`. A platform's differences, such as the port offset, stay out of it.
- `test/pc/network.c`: what needs Linux's sockets or the offset.

From the list there: both ways, full buffers, refused and broken, close with unread data, ports and visitors, connect and close, UDP, too many, wrong calls, the list, restart. New, for both: a visitor that sends and leaves before `accept`; 1 MB each way at once with a reader that sleeps now and then; 100 connections opened and closed one after the other, with the same free memory at the end (within 4 KB, after lwIP's 2 minutes of `TIME_WAIT` or with `tcp_pcb`s in that state counted out).

Where Linux and lwIP really differ, the test accepts both and `doc/` says so; list each such case in the commit message.

## Documents

- `doc/internals/nano.md`: section "Network": limits, buffers, who calls the events, the differences from the emulator. `doc/internals/drivers.md` only if something there was wrong.
- `drivers.md` and `platform.md`, Code maps. OPEN_QUESTIONS "How many connections at once?": remove.

# `/net/names` and `/net/ping` (7.15e)

Goal: a program asks for the addresses of a name, and pings. After 7.15b.

Decisions: `modules/kernel/net.md` "Ping is a stream", "The plan of `net`"; DECISIONS "Looking up names: `/net/names`".

## Names (`kernel/net/names.c`)

- `/net/names/example.com`: a database with `addresses`, a list of texts without port, IPv4 first. `/net/names/93.184.216.34`: one with `name`.
- Each open is a new `Resource`, which asks (`search.h`; for an address, `network_find_name`, with the same queue). `opened` waits. After 30 s it fails with `ERROR_TIME_LIMIT`, also if the program has no limit.
- `ERROR_NETWORK_NOT_FOUND`, `ERROR_NETWORK_NONE`; `ERROR_NOT_SUPPORTED` for an address on the Nano.
- `localhost` gives `127.0.0.1`, and `127.0.0.1` gives `localhost`, without asking.
- The values in a `MemoryDatabase` (`kernel/resolver/db-memory.h`). Without `update`: read-only. `/net/names` itself lists nothing.

## Ping (`kernel/net/ping.c`)

- `/net/ping/example.com`: a stream. `opened` waits for the name, and the first address is used.
- `write`: one ping with as many bytes of data as were written, up to 1,472; more is `ERROR_BAD_REQUEST`. The driver takes only the size (`network_ping`), so what the bytes are doesn't matter. 0 bytes: check that `stream_write` calls the module; if not, `doc/` says that at least 1 is needed.
- `read`: the time of one answer, as `12.4`, in ms with one decimal, in the order in which the answers came. An unreachable computer: the read gives that error, once for each ping.
- Each ping has an owner of its own. At most 8 without an answer or unread: one more gives up the oldest (`network_cancel`), so a lost one never blocks. A lost ping gives nothing: the program uses its limit.
- `close` cancels all.
- They don't count among the 32 connections, but the driver may count them: its `ERROR_NO_MEMORY` is the write's error.

## Tests

`test/kernel/net-names.c` and `net-ping.c`, `fresh`, both, with the fake driver: several addresses, mixed; none; the name of an address; not supported; 6 at once with a driver that takes 4; closed, and given up, in the middle; the answer after the cancel never comes; ping: three with answers in another order, one lost, 9 without an answer, unreachable, sizes, 0.05 ms and 1,234.56 ms, the driver restarted.

`test/pc/net-names.c`: `localhost` and a ping of 127.0.0.1 with the emulator's driver, where Linux allows it (`doc/internals/emulator.md` "Network").

`make test-all`.

## Documents

`doc/internals/net.md`: both, with an example. Code map.

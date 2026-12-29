# `/net`: TCP connections (7.15b)

Goal: `/net/tcp/example.com:80` is a stream, and each connection is in `/net/tcp/connections`. In the emulator; the Nano compiles it. After 7.15a.

Decisions: `modules/kernel/net.md`, all. The driver: `doc/internals/drivers.md` "network.h", `kernel/devices/network.h`. Creating connections and servers is 7.15c.

## Files (`kernel/net/`)

- `net.c`: `MODULE(net_init)`, `resolver_add("net", ...)`, the `NetworkEvents`, the part `net`, the thread `net`, the way from a path to a resource.
- `address.h`, `.c`: texts to `NetworkAddress` and back. No module state, tested alone.
- `search.h`, `.c`: looks up names for all of `net`.
- `connection.h`, `.c`: one connection, its states and its two resources.
- `internal.h`: the lock and what these share.
- See if the Makefile and `platform/nano/kernel.cmake` take the new folder by themselves.

New errors at the end of `error.h`, and in `scripts/pc_link/library.c`: `ERROR_NETWORK_NONE`, "no network"; and `ERROR_IN_USE`, "in use by another program", if 7.12b hasn't added it.

`process.h` gets `int process_current(void);`: the number of the program that this thread runs, 0 for the kernel (from `process_self`).

## Addresses

- `10.0.0.5:80`, `[::1]:80`, `example.com:80`; port 1 to 65535. A host without a port, an empty one, more than 253 bytes, or a character that isn't a letter, digit, `-`, `.` or `_`: `ERROR_FILE_BAD_NAME` in a path, `ERROR_BAD_REQUEST` in a value.
- `localhost` is 127.0.0.1, without asking anybody.

## Locks and threads

- `net_lock` covers all states and lists. It is **never held during a call to the driver**: events come with the driver's own lock held, and take `net_lock`.
- Each connection also has a lock `calling`, held around each driver call that uses its `NetworkConnection`, and never taken in an event. Order: `calling`, `device_begin`, then `net_lock`. So a removal by hand can close while a read is running.
- An event only changes the state, wakes the thread `net`, or calls `resolver_ready`. The thread does what an event asks for: the next step of connecting, closing, time limits.
- `read` and `write` call the driver directly, in the program's thread.
- The driver goes away (`removed_event`): every connection becomes `failed` with `ERROR_NETWORK_CONNECTION_LOST`, and its `NetworkConnection` is forgotten, not closed. Each connection keeps the number of the device's arrival, compared inside `device_begin` before each call, so that an old pointer never reaches a new driver.

## Searches

`search_start(name, owner, done)` and `search_cancel`. The driver takes few at once (4 on the Nano, `network-names.md`): at `ERROR_NO_MEMORY` with another of ours running, it waits in a queue until one ends; with none running, that is the error. The addresses are sorted, IPv4 first, otherwise in the order they came.

## A connection

`finding` → `connecting` → `open` → `ended` or `failed`. `settings` shows the first two as `connecting`.

- `open` of the path makes a new one each time, with the lowest free number as its name, and starts it. No interface is connected, and it isn't this computer (127.x, `::1`): `ERROR_NETWORK_NONE` at once. 32 exist: `ERROR_NO_MEMORY`.
- Each address is tried in order; the error is that of the last.
- `opened`: `OK` when open, the error when failed, otherwise `ERROR_NOTHING_NOW`.
- `close` of `data`: `network_cancel` or `network_close`, and it leaves the list. Its memory goes when `settings` is closed too; until then `state` is `ended`.

**`data`**, a stream:
- `read`: `network_receive`; `ERROR_NETWORK_TRY_LATER` is `ERROR_NOTHING_NOW`; `got` 0 is `ERROR_STREAM_END`, each time. `data_event` calls `resolver_ready`.
- The question (`to` NULL) must be exact, or a program that waits and then reads would sleep, and the driver has no call for it. So it receives 1 byte and keeps it; the next `read` gives it first, and then receives the rest.
- `write`: `network_send`. A flag `room` is cleared before each send, and set again if it took something or by `room_event`. The question answers with the flag: it can be wrong once, after a send that took only a part.
- A failed one gives its error to both, and what wasn't read is lost, as the driver says.

**`settings`**, a database. This task: only read.

| Key | |
|---|---|
| `state` | `connecting`, `open`, `ended`, `failed` |
| `error` | the text of the error; only when failed |
| `from`, `to` | both addresses with ports; `from` is missing until it is open. `to` is what the program asked for; `address` is the one in use |
| `program` | its number, 0 for the kernel |
| `keepalive`, `no_delay` | false at first |
| `sending` | true until it is ended |

`resolver_changed` when one changes by itself.

## The folders

- `/net`: `tcp`, then those of the later tasks. `/net/tcp`: `connections`. `/net/tcp/connections`: the names. Each of these: `data` and `settings`.
- The types are "folder", "stream" and "database". `folder_get` and `type_name` (`kernel/resolver/folder.c`) know only files, folders and links: 7.6a adds the others; if it isn't done, add here only the names, and what `db-keys.c` needs.
- Opening `data` of a connection that has it open: `ERROR_IN_USE`.
- `resolver_changed` on `connections` when one comes or goes.

## The part `net`

The list `connections`: name, state, both addresses, program, bytes sent and received. Values `connections_open` and `searches`.

## Tests

`test/kernel/net-address.c`, both: each form there and back, and every bad one.

`test/kernel/net-tcp.c`, `fresh`, both platforms, with a fake driver as in `devices-network.c`: two addresses of which the first refuses; IPv6 before IPv4 in the answer; no address; a name that never answers, with a limit; no network; `localhost` without a network; events before the call returns; 33 connections; 6 searches with a driver that takes 4; closing in each state; the driver restarted in each state, with a reader waiting; waits: 5 bytes arrive, a large read, and the next wait must sleep; a full driver; the end of the other side after the last byte; `settings` open after the end; a subscriber sees the states; the program's number.
- 4 threads that open, write, read and close, 1,000 rounds, while another lists and reads `settings`; no leaks; also in `make test-threads`.

`test/pc/net-tcp.c`: the emulator's driver against a Linux server of the test: 1 MB each way at once, checked; refused; `network_set_connected(..., false)` in the middle.

`make test-all`, `make test-small`.

## Documents

New `doc/internals/net.md`: paths, keys, errors, an example of a client, how to wait. `resolver.md`: the table of what is registered. `doc/user/api.md` if it lists paths. The links in `doc/internals/README.md`. Code map in `modules/kernel/net.md` (created here).

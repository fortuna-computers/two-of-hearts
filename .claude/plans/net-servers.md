# `/net`: created connections, and servers (7.15c)

Goal: a program creates a connection with a name, changes its options, and serves a TCP port. After 7.15b.

Decisions: `modules/kernel/net.md` "What concerns only the network is in the tree, not in calls", "The stream of a visitor opens only once", "Connections are inside `/net/tcp` and `/net/udp`", "A server can also be created", "The plan of `net`".

## Creating (`update` of `/net/tcp/connections`)

`page1` = {}, then `page1/to` = `"example.com:80"` or `page1/port` = `0`, then the flush.

| The change | Answer |
|---|---|
| Both `to` and `port`, neither, another key, another type of value, a bad address, a port over 65535 | `ERROR_BAD_REQUEST` |
| A name that exists | `ERROR_FILE_EXISTS` |
| A name with `:`, only digits (they are the kernel's), or that isn't a file's name | `ERROR_FILE_BAD_NAME` |
| Moving or changing one | `ERROR_NOT_SUPPORTED` |
| The port is taken | `ERROR_NETWORK_PORT_IN_USE` |
| More than 32 in all | `ERROR_NO_MEMORY` |

- All are checked before the first is made. If a server's port then fails, those already made in the same update are taken back.
- `to` starts connecting, and the flush returns at once. `data` has no `opened`: opening it never waits, `read` and `write` give `ERROR_NOTHING_NOW` until it is open, and then the error if it failed. So the short way and this one have different `Resource` functions for the same connection.
- Gives up connecting after 30 s: `failed`, `ERROR_TIME_LIMIT`. "No network" is found at the flush, but told as `failed`.
- **Removing** an entry, of any kind: `network_close`; who has its `data` open gets `ERROR_GONE` from each call, also in the middle of a wait.
- **`data` not opened within 30 s**: the entry is removed, with a line in the log. The time counts from the creation. The thread `net` does it.
- When a program ends, its handles are closed, so its connections end. One that it never opened goes with the 30 s.

## Changing `settings`

`keepalive`, `no_delay`: true or false, kept and given to the driver when the connection opens, or at once. `sending`: only to false, which is `network_end_sending`; before it opens, remembered until then. True after false: `ERROR_BAD_REQUEST`. A write after it: `ERROR_BAD_REQUEST`. The other keys: `ERROR_NOT_SUPPORTED`. All checked before the first.

## Servers (`kernel/net/server.h`, `.c`)

- `/net/tcp/server/80` opens a stream, and an entry with a number appears in `connections`, whose `data` is that same stream. A created one has its name. In `settings`: `state` (`serving`, `failed`), `error`, `port` (the real one, from `network_local_address`), `program`.
- The port is taken by anyone: `ERROR_NETWORK_PORT_IN_USE`, also when it is one of ours. `/net/tcp/server` lists the ports in use, as streams. Port 0 in the path: `ERROR_FILE_BAD_NAME`, since the program couldn't tell which entry of `connections` is its own; a created one is for that.
- Serving needs no network.
- **The thread accepts**, at `visitor_event`, until `ERROR_NETWORK_TRY_LATER`: each visitor becomes a connection with a number, `open`, `program` 0 until somebody opens it. At most 8 of one server wait to be read; the others wait in the driver, and are accepted when one is read. At `ERROR_NO_MEMORY` it tries again when any connection closes.
- `read` gives one message, `10.0.0.5:53124 /net/tcp/connections/7`, with the address as the sender too. Too small a memory: `ERROR_STREAM_MESSAGE_TOO_LONG`, and it stays. No `write`.
- A visitor whose `data` nobody opened 30 s after it arrived is closed. If it left before, its message still comes, and `data` gives what it had sent, then the end.
- Closing the server frees the port, and closes the visitors that nobody opened, read or not.

## Tests

`test/kernel/net-servers.c`, `fresh`, both, with the fake driver of 7.15b (move it to a file that both use): each row of the table, with nothing made; two in one update, the second wrong; two servers of which the second's port is taken; names; options before and after opening; `sending` false with reading going on; removal during a read; 30 s with the time given by the test, not waited for; the server with 20 visitors at once, read slowly; a visitor opened twice; the server closed with visitors in each state; 32 connections and one more visitor, which gets in when one closes; port 0 and what `settings` shows; the driver restarted.
- 4 threads: a server and three clients, 1,000 visitors; `make test-threads`; no leaks.

`test/pc/net-servers.c`: Linux clients against the emulator's driver, port 80 with its offset, 20 at once, an echo of 100 KB each.

`make test-all`.

## Documents

`doc/internals/net.md`: a server, a created connection, the table above. OPEN_QUESTIONS "A visitor that arrives without a connection": remove, since the thread accepts at once. Code map.

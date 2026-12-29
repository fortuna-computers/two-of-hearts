# `/net/udp` (7.15d)

Goal: UDP as TCP: clients, servers, and answers to a sender. After 7.15c.

Decisions: `modules/kernel/net.md`; DECISIONS "UDP looks like TCP".

| Path | |
|---|---|
| `/net/udp/example.com:53` | sends to that address, and gives only what comes from it |
| `/net/udp/connections/NAME` | created with `to` or `port`, as in TCP; `data` and `settings` |
| `/net/udp/server/5000` | the messages of anyone, with their sender |
| `/net/udp/server/5000/10.0.0.5:53124` | sends to that address from port 5000; only to write |

## How (`kernel/net/udp.h`, `.c`)

- A client: the name is looked up (`opened` waits for it), then `network_open_udp` with port 0. The first address is used; UDP can't know whether it answers. `state` is `connecting` until then, and `open` after.
- Messages from another address or port are thrown away and counted. If `to` is 255.255.255.255, all are taken: nobody answers from that address.
- **Reading**: each open port has a buffer of 65,507 bytes, the largest message, in which one is kept after `network_receive_from`. It makes the question exact and lets a message that is too long stay. `sender` is the address, `10.0.0.5:53124`. Only the buffer's message is kept here; the rest wait in the driver.
- **Writing**: whole messages, `network_send_to`. `ERROR_NETWORK_TRY_LATER`: `ERROR_NOTHING_NOW`, until `room_event`, which wakes all that write through that port. Over 65,507 bytes: `ERROR_BAD_REQUEST`. A server's own stream has no `write`.
- **The answer's path**: needs a numeric address, and the port open by a server, short or created: `ERROR_FILE_NOT_FOUND` otherwise. It isn't in `connections`. When the server closes, it gives `ERROR_GONE`. Several may be open at once, also for the same address. For a server created with port 0, the port in the path is that of its `settings`.
- `/net/udp/server/5000` is a stream with paths inside it: check that `resolver_open` gives the module the whole path (`paths.c` asks for a link at each part), and that `/net/tcp/server/80/x` is `ERROR_FILE_NOT_FOUND`.
- `settings`: `state`, `error`, `from`, `to`, `address`, `program`; a server: `state`, `port`, `program`. No `keepalive`, `no_delay` nor `sending`.
- Creating, removing, the 30 s and the limit of 32: the same code as TCP. A UDP port and a TCP port with one number don't clash.

## Tests

`test/kernel/net-udp.c`, `fresh`, both, with the fake driver: a message there and back; one from a stranger; broadcast; sizes 0, 1, 1,472, 65,507 and one more; too small a memory, then again with enough; a wait after the last message must sleep; a server with 3 senders, answered in another order; an answer to a closed server; full, with two writers waiting; two servers of one port; the driver restarted.

`test/pc/net-udp.c`: against Linux sockets, 1,000 messages each way on this computer.

`make test-all`, `make test-threads`.

## Documents

`doc/internals/net.md`: UDP, with an example of a server. Code map.

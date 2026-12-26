# The emulator's network: names, ping, interfaces and the cable (6.6c2)

**Goal:** the rest of `network.h` in the emulator, and a network that can be cut.

**Decisions:** `modules/kernel/drivers.md` "The emulator's other devices (6.6)". After 6.6c1; read `platform/pc/network.c` first, and `doc/internals/drivers.md` "network.h".

New code goes in `platform/pc/network-names.c` and `network-interfaces.c`, with what they share in `network_internal.h`.

## Names

- `getaddrinfo` and `getnameinfo` wait for the network, perhaps 10 s or more. So each search has a thread of its own: a detached `pthread` with a 256 KB stack, not `thread_create`, since nobody waits for it. At most 8 searches; more: `ERROR_NO_MEMORY`.
- The search is a struct from `malloc`, freed by its thread. `cancel` and `stop` only mark it as given up, with the driver's lock held; the thread takes the lock when it ends, and sends the event only if it isn't marked. So nothing comes after `cancel` or `stop`, and neither waits for the PC's name server. A thread left over by `stop` still counts towards the 8.
- IPv4 only (`AF_INET`, `SOCK_STREAM`), at most 8 addresses, port 0. A name that is an address, such as `10.0.0.1`, gives that address.
- `EAI_NONAME`, `EAI_NODATA`: `ERROR_NETWORK_NOT_FOUND`; the others `ERROR_NETWORK_UNREACHABLE`, with a log line. An empty name, or one over 253 characters: `ERROR_BAD_REQUEST`.
- `find_name`: `NI_NAMEREQD`.
- With no connection (below): only addresses and `localhost` are answered; others are `UNREACHABLE`, by event.

## Ping

- One socket per ping, in the list of connections with a kind of its own: `SOCK_DGRAM` with `IPPROTO_ICMP`, which needs no special rights where `/proc/sys/net/ipv4/ping_group_range` allows it (tried on Andre's Pi on 2026-12-25). `EACCES` or `EPERM`: a log line that names that file, once, and `ERROR_NOT_SUPPORTED`.
- `IP_RECVERR` and `connect` to the address, so that "unreachable" comes as `EPOLLERR` with the reason in `SO_ERROR`. To check first, in a few lines: an address of the local network where nobody is.
- Linux fills in the identifier and the checksum, and gives each socket only its own answers. Check that the type is `ICMP_ECHOREPLY`.
- The time is from just before `send` to the thread's `recv`. After the event the ping is gone. Without an answer it stays until `cancel` or `stop`.
- `size` above 1,472: `ERROR_BAD_REQUEST`.
- `cancel` of something that already ended, or that never was: `OK`.

## Interfaces and the cable

```c
/* pc.h. The cable, or the invented Wi-Fi's connection. Also while the driver is stopped. */
typedef enum { NETWORK_ETHERNET, NETWORK_WIFI, NETWORK_INTERFACES } NetworkInterfaceNumber;
void network_set_connected(NetworkInterfaceNumber, bool connected);
```

- `ethernet` starts connected, `wifi` not. They survive a restart of the driver.
- `interfaces`: always both, in this order. A connected one shows the PC's: address and size of the interface of the default route (`/proc/net/route`, the lowest metric; `getifaddrs`), the gateway from there, and the first IPv4 `nameserver` of `/etc/resolv.conf`. Read at each call. What the PC doesn't have is zeros. A disconnected one has zeros.
- `set_interface`: with `automatic` false, those addresses are kept and shown, also while disconnected; true goes back. `connected` is ignored. An unknown name, IPv6 or a `prefix` above 32: `ERROR_BAD_REQUEST`. A driver restart forgets it, as any setting.
- `interfaces_changed_event` after each real change of either, from the driver's thread (wake it by its `eventfd`).
- **No connection** is both disconnected. When that happens, the thread closes the sockets of all TCP connections whose other side isn't `127.x.x.x`: `failed_event`, with `UNREACHABLE` if it was connecting and `CONNECTION_LOST` if it was open. The pings to outside get `UNREACHABLE`.
- While it lasts: `connect`, `ping` and `send_to` to outside are `UNREACHABLE`; visitors from outside are closed without an event reaching the module more than as a false alarm; UDP messages from outside are thrown away. Servers and UDP ports stay open, and work again afterwards.
- Losing one with the other still connected changes nothing for the connections.

## Steps

1. Interfaces and the cable, with tests. 2. Names. 3. Ping. 4. `make test`, `make test-threads`.
5. Documents, same commit: `doc/internals/emulator.md` "Network" (the two interfaces, no connection, ping's condition, a fixed address changes nothing on the PC); Code map.

## Tests

`test/pc/network-names.c`; must pass on a PC without a network. "Outside" is the PC's own address when it has one (from `interfaces`); without it, those checks are skipped with a line that says so.
- `localhost`, `127.0.0.1` and `10.0.0.1` as names. `no-such-name.invalid`: `NOT_FOUND` or `UNREACHABLE` (without a network). Empty and too long.
- Name of `127.0.0.1`: an answer, whatever it is, comes once.
- `cancel` right after 8 searches of `.invalid` names: returns within 100 ms, and no event comes in the next second. `driver_restart` with searches running.
- Ping `127.0.0.1` with 0, 56 and 1,472 bytes: one event each, OK. Too large; `cancel` after the answer. If pings aren't allowed: skipped, with a line.
- Interfaces: names and order; `size` 1 with `count` 2; the wrong name; fixed and back to automatic; the events; what a driver restart keeps and forgets.
- Cable out: a connection to outside breaks once, with the right error; one to `127.0.0.1` lives; new ones are `UNREACHABLE`; a UDP message from outside is lost; cable in: the same server answers again. With the Wi-Fi in first, taking the cable out breaks nothing.

## Open

Nothing.

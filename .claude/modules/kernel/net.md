# net

`/net`: connections, servers, UDP, names, ping, Wi-Fi, the computer's name, and the clock from the internet. Task 7.15. Design finished 2026-12-28 (Andre).

Decided before: DECISIONS "The network is in the tree: `/net`", "Receiving network connections: `/net/tcp/server/<port>`", "UDP looks like TCP", "Looking up names: `/net/names`", "Open connections are listed in `/net/connections`", "Wi-Fi networks: `/net/wifi`", "Wi-Fi and Bluetooth control". The drivers: `design.md` "Network", `drivers.md` "Network and Wi-Fi on the Nano (5.10)".

What it is for (Andre): the same programs as Ace of Clubs. Servers: `sshd`, `telnetd`, `httpd`, `ftpd`. Clients: `ftp`, `gopher`, mail, `git`, a browser and others. And `ping`. So `/net` must serve programs with many connections at once, in both directions, and ported ones that use sockets.

## `/net` for programs

Decisions, "What concerns only the network is in the tree, not in calls".

```
/net/tcp/example.com:80                the short way: open it as a stream and use it; the open waits, up to its time limit
/net/tcp/connections/7/data            the same connection, as a stream
/net/tcp/connections/7/settings        both addresses, state, options, `sending`
/net/tcp/server/80                     one message per visitor, with its folder in /net/tcp/connections
/net/udp/connections/...               the same for UDP
/net/udp/server/5000                   messages from anyone, with their sender
/net/udp/server/5000/10.0.0.5:53124    sends to that address from port 5000
```

## How a connection goes

- **Simple client** (`gopher`): opens the short path, which finds the address, connects, waits and gives the error; writes, reads until the end of the stream, closes.
- **With control** (a browser):
  1. In `/net/tcp/connections` it creates an entry with a name it chooses, such as `page1`, with `to = "example.com:80"`. `res_flush` starts the connection and returns at once.
  2. It opens `page1/data`, which doesn't wait, and gives it to `res_wait` with everything else. If connecting failed, the first read or write gives the reason; `state` in `page1/settings` shows it too.
  3. Closing `data` ends the connection and removes `page1`. The kernel does the same when the program ends or crashes.
- **Ending only the sending side**: `sending = false` in `settings`. The other side gets the end of the stream, and reading goes on.
- **Server** (`telnetd`): opens `/net/tcp/server/23`, an error if another program has the port. Each read gives one visitor, `10.0.0.5:53124 /net/tcp/connections/7`. It opens `data` in that folder and talks, or hands it to another program. Any program can open it, but only once. Closing the server's stream frees the port: visitors already opened go on, the others are closed.
- **Server with control** (`ftpd`, for its temporary ports): an entry in `/net/tcp/connections` or `/net/udp/connections` with `port` instead of `to`, 0 for any free one, which `settings` then shows (Decisions, "`to` or `port` says if an entry is a connection or a server").
- **UDP client**: opens `/net/udp/example.com:53`, writes a message, reads the answer.
- **UDP server**: opens `/net/udp/server/5000`; `stream_read_from` gives a message and its sender. To answer, it opens the sender's address inside that path, writes and closes.
- Connections made the short way are in `connections` too, with a number for a name.
- The `data` of any connection opens only once; a second program gets "already open" (Decisions, "The stream of a visitor opens only once").

## The rest

**Ping**: a stream, `/net/ping/example.com` (Decisions, "Ping is a stream, `/net/ping/example.com`").

**Wi-Fi**: a program joins a network by adding it to `/net/wifi/known`, and follows its `state`. It is saved once it has connected (Decisions, "A Wi-Fi network is saved only after joining it works"). `nearby` searches while it is open. What the driver does: `design.md` "Wi-Fi control and Bluetooth control".

**Opens that wait**, of a connection or a name: `resolver.md` "`opened` says if an open has finished".

**Interfaces**: `/net/interfaces` has `wifi` and `ethernet`: connected or not, address, gateway, name server. A fixed address: Decisions, "A fixed address belongs to each Wi-Fi network".

**Settings, limits, trying again, and the commands of kshell**: Decisions, "The small choices of `net`".

**The clock**: Decisions, "The kernel sets the clock from the internet".

**The computer's name on the network**: a setting, told to the router (Decisions, "The computer tells the router its name"). The driver `network` needs a call for it.

## Code map

Behavior: `doc/internals/net.md`.

- `kernel/net/net.c`: the folders of `/net`, the driver's events, the thread `net`, the part.
- `kernel/net/address.c`, `.h`: addresses to text and back; no state.
- `kernel/net/search.c`, `.h`: looks up names and addresses for all of `net`, with a queue.
- `kernel/net/names.c`, `.h`: `/net/names`, a database for each open.
- `kernel/net/ping.c`, `.h`: `/net/ping`, a stream for each open.
- `kernel/net/entry.c`, `.h`: what is in a folder `connections`, of any kind, TCP or UDP: the list, names, folders, users, the 30 s, how it ends.
- `kernel/net/begin.c`, `.h`: how each kind begins: its place in the list, looking up the name, taking the port.
- `kernel/net/connection.c`, `.h`: the TCP connections, visitors too: connecting, `data`, `settings`.
- `kernel/net/server.c`, `.h`: the TCP servers: accepting visitors, `data`.
- `kernel/net/udp.c`, `.h`: the UDP clients and servers: `data`, the buffer of one message; and the answers of a server.
- `kernel/net/interfaces.c`, `.h`: `/net/interfaces`, and Ethernet's fixed address, saved and given to the driver.
- `kernel/net/fixed-address.c`, `.h`: what is right for a fixed address, of Ethernet or a Wi-Fi network, and its keys.
- `kernel/net/net-settings.c`, `.h`: `/net/settings`: the computer's name and the clock's settings.
- `kernel/net/net-clock.c`, `.h`: the clock from the internet: the thread `net-clock`, the NTP packets, and what turns it off for tests.
- `kernel/net/wifi.c`, `.h`: `/net/wifi`, the driver's events, and the thread `net-wifi` with its states.
- `kernel/net/wifi-known.c`, `wifi-nearby.c`, `wifi-settings.c`: its three databases. `wifi-saved.c`: the known networks in `/settings/secrets`. All share `wifi.h`.
- `kernel/net/changes.c`, `.h`: the `update` of `connections`: what programs create and remove.
- `kernel/net/internal.h`: `net_lock` and what the files share.
- Tests: `test/kernel/net-clock-packet.c` and `test/pc/net-clock.c` (the clock), `test/kernel/net-address.c`, `net-tcp.c`, `net-servers.c`, `net-names.c`, `net-ping.c`, `net-udp.c` and `net-interfaces.c` (with the fake driver `network-driver.h` and the short forms of `net-tests.h`, for the later tasks too), `test/pc/net-tcp.c` (the emulator's driver against a Linux server), `test/pc/net-servers.c` (20 Linux clients at once), `test/pc/net-names.c` (this PC alone), `test/pc/net-udp.c` (sockets of Linux), `test/user/network.py` (addresses, name and Wi-Fi, from the PC), `test/kernel/net-programs.c` (two programs against each other, `net-client.c` and `net-server.c` of `test/programs/`, on both platforms), `test/nano/net.c` (over real Wi-Fi) and `net-speed.c` (`make nano-speed ARGS=--net`), which join with `test/nano/net-join.h`. Wi-Fi: `test/kernel/net-wifi.c` and `net-wifi-known.c` (saving and fixed addresses), with the fake `wifi-driver.h` and the short forms of `wifi-tests.h`, `test/pc/net-wifi.c` (the emulator's networks).

## Decisions

- **2026-12-28, The stream of a visitor opens only once (7.15).** (Andre.) Any program can open the path that a server gets for a visitor; the second one gets an error, "already open". Why: two programs reading one connection would each get random pieces, and nothing else in the system has permissions. The cost: if a wrong program opens it first, the server loses that visitor. A server hands a visitor to another program already open, or by its path. Rejected: only the program that has the port open, a special rule. Since later the same day it holds for every connection, for the same reason.
- **2026-12-28, What concerns only the network is in the tree, not in calls (7.15).** (Andre. Where the folders are, since later the same day: "Connections are inside `/net/tcp` and `/net/udp`".) Each connection is a folder in `/net/connections`, with `data` and `settings`; a program that needs control creates it there, with a name it chooses, as things are created in `/shared`. `/net/tcp/example.com:80` stays as the short way. The answer to a UDP sender goes to a path inside that of the port. Why: calls that only the network supports would make `/net` almost meaningless; this way it shows everything about a connection, as in Plan 9, and simple programs don't change. The cost: control takes more steps (create, flush, open), and a UDP server opens a stream for each sender it answers; the POSIX library hides both. Replaces, from the same day and before any code, three calls and a flag: `stream_write_to`, `stream_end_writing`, `stream_open_details` and `OPEN_IN_BACKGROUND`. `stream_read_from` stays, since messages between programs use it too.
- **2026-12-28, A Wi-Fi network is saved only after joining it works (7.15).** (Andre.) Adding it to `/net/wifi/known` returns at once and its `state` shows the progress, as in Bluetooth; it goes to `/settings/secrets` once it has connected the first time. Why: a mistyped password is never saved. The cost: a network out of range can't be added in advance, and a weak signal, which the C6 can report as a wrong password, may mean typing a good one again. Rejected: saving at once (Claude's pick).
- **2026-12-28, The computer tells the router its name (7.15).** (Andre.) It is sent when asking for an address (DHCP), and is a setting. Why: with four servers, a name is easier to type than an address that may change, and this costs one small addition to the driver `network`. The cost: whether `ssh two-of-hearts` works depends on the router. Answering to `two-of-hearts.local` too: "No `two-of-hearts.local`".
- **2026-12-28, Ping is a stream, `/net/ping/example.com` (7.15).** (Andre.) Each write sends one ping, with the data written, and each read gives the time of its answer as text, in milliseconds, such as `12.4`. Why: the usual calls, time limits and `res_wait` all work, and `ping` is a short loop. Rejected: a database whose opening sends one ping, which looks the name up each time.
- **2026-12-28, A fixed address belongs to each Wi-Fi network (7.15).** (Andre.) It is in the network's entry in `/net/wifi/known`; without one, the router gives the address. Ethernet's is in `/net/interfaces/ethernet`. `/net/interfaces/wifi` shows the address in use. Why: an address is right only on the network it was chosen for, so it is set once and other networks stay automatic. The cost: Wi-Fi's and Ethernet's are in different places. Rejected: one for the whole Wi-Fi.
- **2026-12-28, The kernel sets the clock from the internet (7.15).** (Andre.) By itself, with NTP: whenever the network connects, and then once a day. Settings turn it off and name the server. Why: every program counts on a right clock (dates of files, certificates), and it should work before any program runs; the board has no battery for it yet. The cost: a little more code in the kernel, and a server contacted without being asked. Rejected: a program, `ntp`.
- **2026-12-28, The small choices of `net` (7.15).** (Claude's picks, Andre agreed.)
  - Wi-Fi: settings in `/net/wifi/settings`, `on` (yes) and `country`.
  - When the network drops, `net` tries again after 1, 2, 4... up to 60 s, and never gives up on a saved one.
  - In a first join, "wrong password" is believed only after 3 tries. Why: a weak signal can look the same. A network that worked before is never declared wrong, only tried again.
  - Adding a network while on another switches to it; if joining fails, it goes back to the old one. While connected, it doesn't switch by itself to a stronger known one. Removing the one in use disconnects it, and the strongest other known one is joined.
  - At most 32 connections in the whole system, the driver's limit; one more is an error.
  - Without any network, opening fails at once with "no network". A connection created in `/net/tcp/connections` gives up connecting after 30 s.
  - The addresses of a name are tried in order, IPv4 first. An IPv6 address is written `[::1]:80`. `localhost` is this computer, and works without a network.
  - A visitor that the server doesn't open within 30 s is closed.
  - `keepalive` and `no_delay` start off, as in POSIX.
  - On the Nano, `/net/names/<address>` is "not supported": lwIP can't do it.
  - `/net/settings`: `name` (`two-of-hearts`), `set_clock` (yes), `clock_server` (`pool.ntp.org`).
  - Kshell: `wifi` (the state), `wifi scan`, `wifi join NAME` (asks for the password, shows the progress), `wifi forget NAME`; and `ping NAME`.
- **2026-12-28, A server can also be created in `/net/connections` (7.15).** (Andre. Since later the same day without `type`: "`to` or `port` says if an entry is a connection or a server".) An entry with `type = "tcp server"` or `"udp server"` and `port`, where 0 is any free one; its `settings` show the real port, and its `data` gives the visitors or messages. Why: `ftpd` opens a temporary port for each file and tells the client its number, and ported programs do the same; the short path has no place to read it. The cost: one more `type`, and a second way to start a server. Rejected: each program trying ports until one is free.
- **2026-12-28, Without a card, a joined Wi-Fi network isn't saved (7.15).** (Claude's pick, Andre agreed.) Joining works; the network stays in `known` until the computer restarts, and its entry says that it wasn't saved. Why: secrets are on the card, and the network is still useful.
- **2026-12-28, Connections are inside `/net/tcp` and `/net/udp` (7.15).** (Andre.) In `/net/tcp/connections` and `/net/udp/connections`; there is no `/net/connections`. Why: the path says TCP or UDP, so an entry needs no key for it. The key planned, `type`, already means file or folder in every folder. A folder `connections` keeps the names that programs invent apart from the addresses. The cost: all the connections are in two lists. Rejected: `/net/connections` with a key `kind` (Claude's pick); the entries directly in `/net/tcp`.
- **2026-12-28, `to` or `port` says if an entry is a connection or a server (7.15).** (Claude's proposal, Andre agreed.) `to = "example.com:80"` connects; `port = 0` serves. Both, or neither, is an error. Why: no other key is needed.
- **2026-12-28, The plan of `net` (7.15).** (Claude's picks, Andre agreed.)
  - The driver gets `network_set_name`; the router hears the name the next time that an interface asks for an address.
  - `settings` of a connection: `state`, `error`, `from`, `to`, `program`, `keepalive`, `no_delay`, `sending`; of a server: `state`, `port`, `program`.
  - A created entry whose `data` nobody opens within 30 s is removed, as a visitor. Why: a program that ends before opening it would leave it there for ever.
  - Removing an entry by hand ends the connection, and its program gets an error.
  - A UDP client gets only what comes from the address it asked for. Why: a stranger can't fake an answer.
  - `/net/names/example.com` has `addresses`, a list, and `/net/names/93.184.216.34` has `name`. Each open asks again, and gives up after 30 s.
  - A lost ping gives nothing, and the program uses its time limit; an unreachable computer is an error of the read.
  - Each network in `known` has `state`, `error`, `saved` and its fixed address. The password can be set there but not read. Why: it doesn't appear on the screen by accident. It can still be read in `/settings/secrets`.
  - A time server that doesn't answer is asked again after 1 minute, 2, 4... up to 1 hour.
- **2026-12-28, How `net` is built (7.15).** (Claude's picks, not asked.)
  - Two threads: `net` for connections, `wifi` for Wi-Fi. Why: saving a network on the card mustn't hold connections.
  - The clock is set by a thread that uses `/net/udp` and `/dev/clock` as a program would. Why: no new interface between modules.
  - Names wait in a queue when the driver takes no more. Why: lwIP looks up 4 at once, and a browser asks for more.
  - The kernel keeps 1 byte of TCP, or one message of UDP, that it received to answer a wait. Why: the driver can't say whether there is something without giving it.
- **2026-12-30, What building the connections settled (7.15.2).** (Claude's picks, not asked.)
  - A connection doesn't keep the number of the device's arrival, as was planned: its pointers are forgotten under `net_lock`, in the same moment in which a call asks for the driver. Why: the same guarantee, with less.
  - The driver gets a new number as `owner` for each address that is tried, never used again. Why: a late event finds nobody.
  - The thread `net` starts with the first connection, and the folders are made when first opened. Why: the memory budget of a small microcontroller, and a computer without a network pays nothing.
  - At most 8 addresses of a name are tried, and only the first network driver is used; the log tells of another.
  - What isn't exactly an IPv4 address, such as `10.0.0.256`, is a name. Why: the lookup gives the error.
  - The folder of a connection that ended gives `ERROR_GONE`; its `settings`, if still open, say `ended`.
- **2026-12-30, What building the servers settled (7.15.3).** (Claude's picks, not asked.)
  - Connections and servers are both an `Entry`, whose users are counted. Why: UDP will need the same list, names, limits and ends.
  - The thread `net` also starts when `connections` is opened to write. Why: only opens come one at a time, so only they can start it safely.
  - If a flush fails while its changes are made, what it had created is taken back, but what it had removed stays removed. Why: an ended connection can't be brought back.
  - A server's `settings` are only read. In a visitor's, `to` and `address` are both its address.
  - A visitor that is ended before it was read takes its message with it. Why: its folder isn't there any more.
  - An option that the driver refuses when a connection opens is only logged. Why: the connection is still useful.
  - A visitor accepted while a program took the last of the 32 places is kept, so there can be 33 for a moment. Why: the alternative is to cut it off.
- **2026-12-30, What building names and pings settled (7.15.5).** (Claude's picks, not asked.)
  - A computer that the driver knows at once to be unreachable is told by the read too, not by the write. Why: a program looks for the error in one place.
  - When the driver stops, the pings without an answer give "connection lost", and the stream works again with the new driver. Why: a ping has no connection to lose, and the address is known.
  - An IPv6 address has no brackets in `/net/names` and `/net/ping`. Why: there is no port.
  - 127.x.x.x and `::1` are `localhost`, also without a driver.
  - The name of an address that isn't a right host name is "not found". Why: whoever owns an address can put any text there.
- **2026-12-30, What building UDP settled (7.15.4).** (Claude's picks, not asked.)
  - How a connection or server begins is one code for TCP and UDP, `begin.c`. Why: only the driver's call and what `data` does are different.
  - The buffer for one message, 64 KB, is part of each client and server. Why: a read never fails for lack of memory.
  - An answer's path is "not found" for anything that isn't an address in numbers with a port that somebody serves. Why: one error for "it can't be answered there".
  - An unreachable computer is told by the write, not by the read as in ping. Why: the write is what fails, and no answer is owed.
  - The part `net` has TCP and UDP in one list, with `protocol` and `ignored`. Why: one place to see who uses the network.
- **2026-12-30, No `two-of-hearts.local` (7.29, dropped).** (Andre, Claude's pick.) The computer doesn't answer to its name by mDNS. Why: it only helps to reach the board from another computer when the router doesn't pass on the name it got by DHCP, and nobody has met that yet; it would need messages to a group in the driver, on both platforms, a responder always listening, and a special case in the emulator, which has the PC's address. Without it, a fixed address or a line in the other computer's `hosts` does the same. To reopen if the name doesn't work on Andre's router after 7.15.10.
- **2026-12-30, What building the interfaces and the settings settled (7.15.6).** (Claude's picks, not asked.)
  - What a change of Ethernet doesn't mention keeps its present value, also what the router gave. Why: `automatic = false` alone then fixes the addresses that work.
  - `network_set_name` itself refuses a wrong name. Why: one rule for all drivers, in one place. A driver may still take less, and then the name isn't changed.
  - One wrong value of Ethernet's in the file makes it automatic. Why: half of a fixed address reaches nobody.
  - The thread `net` starts with the computer when there is a network driver. Why: it gives the name and the address, since the driver can't be called from its events. Replaces "starts with the first connection" of 7.15.2; a computer without a network still pays nothing.
  - What the interfaces show is what the driver last told, asked at each open, after its event and after a change. Why: only so can the differences be told to who subscribed.
  - A driver forgets its settings before its device is there, or when it stops, never after `device_add`. Why: the module gives them at once, and they were lost now and then.
- **2026-12-30, What building Wi-Fi settled (7.15.7.1).** (Claude's picks, not asked.)
  - A known network whose new password fails is `failed`, with `error`, until the old one connects it again. Why: as `away`, nobody could tell that the new one was refused. Open: OPEN_QUESTIONS.
  - A first join cut by the radio going off or a restart of the driver begins again after it. Why: the user asked for it, and nothing was refused.
  - Names that aren't UTF-8 or have control characters are ignored. Why: keys must be text, and such a name from the air would crash the kernel.
  - The 32 networks of `known` include the failed ones, at most 8 of them. Why: one limit for what is shown.
  - An empty `country` leaves the present one in the driver until a restart. Why: the driver has no call to take it back.
  - The thread calls `wifi_leave` before each join. Why: no late event of the network before is then taken for one of the new one.
  - One search serves `nearby` and the choice of a known network, always asked for 30 s and stopped when nobody wants it. Why: the driver has only one at a time.
- **2026-12-30, What building the saved networks settled (7.15.7.2).** (Claude's picks, not asked.)
  - The rules of a fixed address are in `fixed-address.c`, for Ethernet and Wi-Fi. Why: one rule in one place.
  - A network in the file with any wrong value is ignored whole. Why: half of it could join with the wrong address or password.
  - One flush may change the addresses of several networks, but joins only one. Why: only joining takes turns.
  - Adding a known network again keeps its fixed address. Why: it is how a new password is given, and the address is still right.
  - `saved` is false from a change until it is on the card. Why: who waits for it knows when a restart is safe.
  - A removal that can't be saved is logged as "may be back". Why: without the card, whether the file had it can't be known.
  - The address is given again when the network's driver restarts. Why: the driver forgets it, while the Wi-Fi stays connected.
  - The thread `net-wifi` has 8 KB of stack, from 4. Why: it saves on the card, as the thread of `settings`.
- **2026-12-30, What building the clock settled (7.15.8).** (Claude's picks, not asked.)
  - The file is `net-clock.c`. Why: `kernel/clock.h` exists, and `#include "clock.h"` inside `kernel/net/` would find the wrong one.
  - An empty start asks nobody, besides the emulator's `--no-net-clock`. Why: only tests start so, on the board too.
  - Nobody is asked before the settings are read. Why: the default server would get a question that the user had turned off.
  - An answer that comes after the settings changed is thrown away. Why: it may be of the wrong server, or not wanted any more.
  - The thread has 8 KB of stack. Why: 4 overflowed on the Nano, while opening a path.
- **2026-12-31, Sockets need only this side's address (7.15.11).** (Andre asked for just enough for POSIX, and left the choices to Claude.) A new entry in `connections` can have `from`, an address and a port: with `to`, a connection from there; alone, a server there. Why `from`: `settings` already has it with that meaning. The calls of the driver get the same address. The comparison, on paper, with `sys/socket.h`, `netdb.h` and `arpa/inet.h`, their flags and options, found nothing else that the kernel must have (`posix.md`, addition 11).
  - One server for each port, also with different addresses. Why: the paths of the servers have only the port. The cost: a program can't serve 127.0.0.1 and another address with the same port, as POSIX allows.
  - `/net` checks that itself, in `show_server` with `net_lock`, after the driver has given the port (7.15.11.2). Why: the drivers allow one port at different addresses, and of two servers at once only one may pass.
  - Left out, not being in POSIX for IPv4: groups of computers (multicast). A program that needs it, such as one for mDNS, gets an error.
  - In the driver (7.15.11.1), one port can have connections to several places, but one to each: the second is `ERROR_NETWORK_PORT_IN_USE`. Why: Linux and lwIP both allow it; Linux's own error for it, "address not available", would look like a wrong address.
  - On the Nano, a connection from a port first frees what lwIP keeps for 2 minutes of an old one between the same two ports (`forget_old_ones` in `platform/nano/network-tcp.c`, from lwIP's private list `tcp_tw_pcbs`). Why: `tcp_connect` refuses it even with `SOF_REUSEADDR`, and on 127.0.0.1 the old end never answers the new one.
  - Where lwIP allows more than Linux, it stays so: a connection with the port of a server, and servers at one address and at any with the same port. Why: `/net` allows only one server for each port anyway.
- **2027-01-01, What using it over real Wi-Fi settled (7.15.10).** (Claude's picks, not asked.)
  - The tests over Wi-Fi have no card, and so never touch the networks that the board knows. Why: the plan wanted the secrets put back at the end, which a crash would skip.
  - The refusal of a wrong password by the access point is only run by hand (`net:password`). Why: its three tries take 26 s, and a test may take 30.
  - What the module costs in speed is measured with the PC script of the driver's own test, in turns with it. Why: the speed changes within minutes, from 1.5 to 5.2 MB/s. It was 8% to send and 1% to receive (`reports/7.15.10.md`), so nothing was tuned.

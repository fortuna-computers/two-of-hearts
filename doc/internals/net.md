# Network connections

`/net`, by the module `net` (`kernel/net/`): programs reach other computers by path, and see every connection there.
Programs use it through [`b2h-network.h`](../developer/b2h-network.md), or directly.
Today TCP and UDP, connections that a program starts and servers, names, ping, the computer's own addresses and its
name, the clock from the internet, and the Wi-Fi networks that it joins.

- [Connecting](#connecting)
- [Serving](#serving)
- [Creating a connection or server](#creating-a-connection-or-server)
- [Addresses](#addresses)
- [Reading and writing](#reading-and-writing)
- [The connections that there are](#the-connections-that-there-are)
- [Settings](#settings)
- [UDP](#udp)
- [Names](#names)
- [Ping](#ping)
- [The computer's addresses](#the-computers-addresses)
- [The computer's name and clock](#the-computers-name-and-clock)
- [The clock from the internet](#the-clock-from-the-internet)
- [Wi-Fi](#wi-fi)
- [Errors](#errors)
- [On the Nano](#on-the-nano)
- [Looking](#looking)
- [Inside](#inside)

## Connecting

To open `/net/tcp/` and an address is to connect. The result is a [stream](stream.md):

```c fragment
static const char question[] = "GET / HTTP/1.0\r\nHost: example.com\r\n\r\n";
char answer[512];
Stream *page;
size_t got;

Error e = stream_open("/net/tcp/example.com:80", OPEN_WRITE, &page, 10000);
if (e != OK)
    return e; /* ERROR_NETWORK_REFUSED, ERROR_TIME_LIMIT... */
e = stream_write(page, question, sizeof question - 1, NULL, 10000);
while (e == OK) {
    e = stream_read(page, answer, sizeof answer, &got, 10000);
    if (e == OK)
        show(answer, got);
}
stream_close(page); /* e is ERROR_STREAM_END if all of it came */
```

- The open [waits](resolver.md#an-open-that-takes-long) until the other side has answered, or its limit passes.
  Then nothing is left of the connection.
- Each open makes another connection, also to the same address. There can be 32 in the whole computer, with the
  servers and those of UDP.
- A name may have several addresses. They are tried one after the other, IPv4 first, 8 at most. If none works, the
  error is that of the last one.
- `stream_close` ends the connection. So does the end of the program.

## Serving

To open `/net/tcp/server/` and a port is to serve it. The result is a stream with one message for each visitor: its
address, and the folder of its connection.

```
10.0.0.5:53124 /net/tcp/connections/7
```

```c fragment
char message[120], path[120];
Stream *server, *visitor;
size_t got;

Error e = stream_open("/net/tcp/server/23", OPEN_READ, &server, 0);
if (e != OK)
    return e; /* ERROR_NETWORK_PORT_IN_USE... */
while (stream_read(server, message, sizeof message - 1, &got, FOREVER) == OK) {
    message[got] = '\0';
    snprintf(path, sizeof path, "%s/data", strchr(message, ' ') + 1);
    if (stream_open(path, OPEN_WRITE, &visitor, 0) == OK)
        talk_to(visitor); /* and stream_close */
}
stream_close(server);
```

- The address is also the message's [sender](stream.md). If the memory is too small the message stays, with
  `ERROR_STREAM_MESSAGE_TOO_LONG`. Nothing can be written.
- Any program may open the visitor's `data`, but only once: whoever is first has the visitor.
- A visitor whose `data` nobody opens within 30 s is closed, and its message goes too if it wasn't read.
- One that has left before it was read still comes. Its `data` gives what it had sent, and then the end or the error.
- At most 8 visitors wait to be read. The others wait in the driver, as when there are 32 connections already.
- `stream_close` frees the port. The visitors that somebody has opened stay, and the others are closed.
- One server for each port: for a second it is `ERROR_NETWORK_PORT_IN_USE`. The port goes from 1 to 65535; for any
  free one, [create](#creating-a-connection-or-server) the server.
- Serving needs no network, only its driver.
- `/net/tcp/server` is a folder with the ports that are served now.

## Creating a connection or server

A program that needs control makes an entry in `/net/tcp/connections`, with a name that it chooses, and sets in it:

| Set | Makes |
|---|---|
| `to` | a connection |
| `to` and `from` | a connection from that address and port of this computer |
| `port` | a server at all of this computer's addresses |
| `from` | a server at that address and port, reached only there |

```c fragment
Database *all;
Stream *page;

Error e = db_open("/net/tcp/connections", OPEN_WRITE, &all, NULL, 0);
if (e != OK)
    return e;
db_set_empty(all, "page1", DB_OBJECT);
db_set_text(all, "page1/to", "example.com:80"); /* or db_set_int(all, "page1/port", 0) */
e = db_close(all); /* it begins to connect, and this doesn't wait */
if (e == OK)
    e = stream_open("/net/tcp/connections/page1/data", OPEN_WRITE, &page, 0);
```

- The open of `data` doesn't wait either. Reads and writes wait until the connection is open, as does `res_wait`. If it
  failed they give the reason, which is also in `settings`. So is "no network".
- It gives up connecting 30 s after it was created, with `ERROR_TIME_LIMIT`.
- If nobody opens `data` within 30 s, the entry is removed, a server too. The log tells.
- Closing `data` removes the entry.
- With `port = 0` a server gets any free port, which its `settings` tell.
- `from` is an address in numbers, or `localhost`, and always a port: `127.0.0.1:8080`. `0.0.0.0:5000` is any address,
  and `10.0.0.7:0` any free port.
- What is wrong with the `from` of a connection comes as when it fails: `ERROR_NETWORK_PORT_IN_USE`, or
  `ERROR_BAD_REQUEST` for an address that isn't this computer's. Of a server, the flush gives it.
- One server for each port, also when their addresses are different.
- To remove an entry, of any kind, ends it. Who has its `data` open gets `ERROR_GONE`, also in the middle of a wait.
- All that is set of one entry comes together, before the next one.

A server for this computer alone, which no other can reach:

```c fragment
Database *all;
Stream *server;

Error e = db_open("/net/tcp/connections", OPEN_WRITE, &all, NULL, 0);
if (e != OK)
    return e;
db_set_empty(all, "local", DB_OBJECT);
db_set_text(all, "local/from", "127.0.0.1:8080");
e = db_close(all); /* ERROR_NETWORK_PORT_IN_USE... */
if (e == OK)
    e = stream_open("/net/tcp/connections/local/data", OPEN_READ, &server, 0);
```

All changes of a flush are checked before the first is made. If one fails after that, such as a port that is taken,
those that the same flush had created are taken back; what it had removed stays removed.

| Error of the flush | When |
|---|---|
| `ERROR_BAD_REQUEST` | `port` together with `to` or `from`, or none of them; another key or type; a bad address; a port over 65535; a server at an address that isn't this computer's |
| `ERROR_FILE_EXISTS` | the name is there already |
| `ERROR_FILE_BAD_NAME` | the name has a `:` or only digits, which are the kernel's, or can't be a file's |
| `ERROR_FILE_NOT_FOUND` | what is removed isn't there |
| `ERROR_NOT_SUPPORTED` | an entry is changed or moved |
| `ERROR_NETWORK_PORT_IN_USE` | another server has the port, also at another address |
| `ERROR_NETWORK_NONE` | a server, without a network driver |
| `ERROR_NO_MEMORY` | also when there would be more than 32 |

## Addresses

| Path after `/net/tcp/` | |
|---|---|
| `example.com:80` | a name, which is looked up |
| `10.0.0.5:80` | IPv4 |
| `[::1]:80` | IPv6, in brackets |
| `localhost:80` | this computer, 127.0.0.1; nobody is asked |

- The port is always needed, from 1 to 65535.
- A name has letters, digits, `-`, `.` and `_`, and at most 253 characters.
- What isn't exactly an IPv4 address, such as `10.0.0.256`, is taken as a name, and so isn't found.
- This computer (127.x.x.x and `::1`) can be reached without any network.

## Reading and writing

As in any stream, with its limits and [`res_wait`](stream.md):

- A read gives what has arrived, up to what was asked for. When the other side has ended and everything was read, it is
  `ERROR_STREAM_END`, every time.
- A write returns when the data is on its way, not when it has arrived.
- `res_wait` with `WAIT_READ` returns when there is something to read, the end or an error. With `WAIT_WRITE` it
  returns when a write may work: after one that took only a part, the next may still have to wait.
- When the connection is lost, reads and writes give the error, and what had arrived but wasn't read is gone.

## The connections that there are

`/net/tcp/connections` is a [folder](folder.md) with one folder for each connection and server. Its name is the one
that a program gave it, or the lowest free number:

```
/net/tcp/connections/1/data        the stream
/net/tcp/connections/1/settings    a database about it
```

`data` opens only once: for others it is `ERROR_IN_USE`. Whoever used a short path has it open already.

- A connection leaves the folder when its `data` is closed. A `settings` that is still open then says `ended`.

## Settings

Anyone can open `settings`:

| Key | |
|---|---|
| `state` | `connecting`, `open`, `ended` or `failed`; of a server `serving`, `ended` or `failed` |
| `error` | why, in words. Only when it failed |
| `from` | this computer's address and port. Missing until it is open. Of a server, where it is reached: `0.0.0.0:80` is at all addresses |
| `to` | what the program asked for, or the address of a visitor. Not of a server |
| `address` | the address of `to` in use, or being tried. Missing while the name is looked up. Not of a server |
| `port` | only of a server: the real one |
| `program` | the number of the program, 0 for the kernel, or for a visitor that nobody has opened |
| `keepalive` | asks a silent other side, now and then, whether it is still there. False at first. Not of a server |
| `no_delay` | sends small pieces at once, without waiting for more. False at first. Not of a server |
| `sending` | true until this side has ended its sending. Not of a server |

The last three can be changed, also before the connection is open. The other keys give `ERROR_NOT_SUPPORTED`, and a
server's settings are only read.

- `sending = false` tells the other side that nothing more comes: it reads the end, and can go on sending. From then
  on a write is `ERROR_BAD_REQUEST`, and so is `sending = true`.
- Who [subscribes](database.md#db_subscribe) to `settings`, or to one of the folders, is told of each change.

## UDP

UDP sends single messages: each arrives whole or not at all, perhaps twice or in another order, and nobody is told.
The paths are those of TCP, with `udp`:

| Path | |
|---|---|
| `/net/udp/example.com:53` | sends to that address, and gives only what comes from it |
| `/net/udp/server/5000` | gives the messages of anyone. Nothing can be written |
| `/net/udp/server/5000/10.0.0.5:53124` | sends to that address from port 5000. Only to write |
| `/net/udp/connections` | those that there are, and where they are [created](#creating-a-connection-or-server) |

A client writes a message and reads the answer. A server learns who sent each one, and answers by opening that
address inside its own path:

```c fragment
char message[512], sender[SENDER_SIZE], path[100];
Stream *server, *answer;
size_t got;

Error e = stream_open("/net/udp/server/5000", OPEN_READ, &server, 0);
if (e != OK)
    return e; /* ERROR_NETWORK_PORT_IN_USE... */
while (stream_read_from(server, message, sizeof message, &got,
                        sender, sizeof sender, FOREVER) == OK) {
    snprintf(path, sizeof path, "/net/udp/server/5000/%s", sender);
    if (stream_open(path, OPEN_WRITE, &answer, 0) == OK) {
        stream_write(answer, message, got, NULL, 1000); /* the same back */
        stream_close(answer);
    }
}
stream_close(server);
```

- Each write sends one message, and each read gives one, with its [sender](stream.md), such as `10.0.0.5:53124`. A
  message has from 0 to 65,507 bytes; more is `ERROR_BAD_REQUEST`. Over 1,472 it travels in pieces, and is lost if one
  of them is.
- If the memory is too small, the read is `ERROR_STREAM_MESSAGE_TOO_LONG`, and the message stays.
- The open of a client waits only for the name, and uses its first address. Whether anybody is there isn't known, so
  a read needs a limit.
- What comes to a client from another address or port is thrown away, and counted in [`ignored`](#looking). Only one
  that sends to everybody on the local network, `255.255.255.255`, hears anyone.
- When there is no room to send, the write waits. If the computer can't be reached at all, it is
  `ERROR_NETWORK_UNREACHABLE`.
- To answer, the port must be served by somebody, by its short path or created, and the address must be in numbers:
  or else `ERROR_FILE_NOT_FOUND`. Many answers may be open at once, also to the same address. They aren't in
  `connections`. When the server closes, a write is `ERROR_GONE`.
- A server created with `port = 0` is answered through the port in its `settings`.
- `settings` has `state`, `error`, `from`, `to`, `address` and `program`, or those of a server, and is only read. In
  the `from` of a client the address is `0.0.0.0`, any of this computer's, unless it was created with another.
- Names in `/net/udp/connections` and in `/net/tcp/connections` don't clash, nor do the ports. The 32 are of both
  together.
- Each client and server takes 64 KB of memory while it is open, for the largest message.

## Names

`/net/names/` and a name, or an address, is a [database](database.md) with what the network knows about it:

| Path | Key | |
|---|---|---|
| `/net/names/example.com` | `addresses` | a list of texts, such as `93.184.216.34`, IPv4 first |
| `/net/names/93.184.216.34` | `name` | the name of that address |

```c fragment
Database *db;
char address[48];

Error e = db_open("/net/names/example.com", OPEN_READ, &db, NULL, 10000);
if (e != OK)
    return e; /* ERROR_NETWORK_NOT_FOUND, ERROR_TIME_LIMIT... */
e = db_get_text(db, "addresses/0", address, sizeof address, NULL);
db_close(db);
```

- No port, and an IPv6 address has no brackets: `/net/names/::1`.
- The open waits for the answer. After 30 s it is `ERROR_TIME_LIMIT`, also if the program has no limit.
- Each open asks again. What is open doesn't change, and is only read.
- `localhost` is 127.0.0.1, and the name of 127.x.x.x and `::1` is `localhost`. Nobody is asked, so that works
  without a network.
- The name of an address needs a driver that can find it. The Nano's can't: `ERROR_NOT_SUPPORTED`.
- A list of `/net/names` is empty: any name can be opened there.

## Ping

`/net/ping/` and a name or an address, written as in [names](#names), is a [stream](stream.md). Each write sends one
ping, and each read gives the time of one answer:

```c fragment
static const char data[56];
char time[16];
size_t got;
Stream *ping;

Error e = stream_open("/net/ping/example.com", OPEN_WRITE, &ping, 10000);
if (e != OK)
    return e;
e = stream_write(ping, data, sizeof data, NULL, 0);
if (e == OK)
    e = stream_read(ping, time, sizeof time, &got, 1000);
if (e == OK)
    show(time, got); /* 12.4 */
stream_close(ping);  /* ERROR_TIME_LIMIT: the ping was lost */
```

- The open waits for the address of the name, and the first one is used.
- The ping has as many bytes of data as were written, from 0 to 1,472. What they are doesn't matter: others are sent.
- The time is text, in milliseconds with one decimal, without a zero at the end. In less memory than it needs, the
  read is `ERROR_STREAM_MESSAGE_TOO_LONG`, and the time stays.
- The times come in the order of the answers, which may not be that of the pings.
- A lost ping gives nothing, so a read needs a limit.
- If the computer can't be reached, the read gives `ERROR_NETWORK_UNREACHABLE`, once for each ping. If the network's
  driver stopped, it is `ERROR_NETWORK_CONNECTION_LOST`; the stream can be used again once the driver is back.
- At most 8 pings of a stream wait for an answer or to be read. One more gives up the oldest, so a write never waits.
- The write fails with `ERROR_BAD_REQUEST` if there is too much data, `ERROR_NETWORK_NONE` without a driver,
  `ERROR_NO_MEMORY` if the driver has no room, and `ERROR_NOT_SUPPORTED` if it can't ping: in the emulator, where
  [Linux doesn't allow it](emulator.md#ping).
- `stream_close` gives up those that are left.
- Pings aren't in `/net/tcp/connections`, nor among its 32. The driver may count them among its own.

## The computer's addresses

`/net/interfaces` is a folder with a database for each way that the computer has to a network, `ethernet` and `wifi`:

| Key | |
|---|---|
| `connected` | true or false |
| `automatic` | true: the router gives the addresses |
| `address`, `gateway`, `name_server` | texts, such as `10.0.0.5`. Empty when there is none |
| `prefix` | the size of the local network: 24 is 255.255.255.0. 0 when there is none |

Who [subscribes](database.md#db_subscribe) to one of them, or to the folder, is told of each change.

A fixed address for Ethernet is set there:

```c fragment
Database *ethernet;

Error e = db_open("/net/interfaces/ethernet", OPEN_WRITE, &ethernet, NULL, 0);
if (e != OK)
    return e;
db_set_bool(ethernet, "automatic", false);
db_set_text(ethernet, "address", "10.0.0.50");
db_set_int(ethernet, "prefix", 24);
db_set_text(ethernet, "gateway", "10.0.0.1");
db_set_text(ethernet, "name_server", "10.0.0.1");
e = db_close(ethernet);
```

- It counts at once, which breaks the connections that go through Ethernet, and is kept through restarts.
- What isn't set keeps its present value. So `automatic = false` alone fixes the addresses that the router gave.
- `address` and `prefix`, from 1 to 30, are needed. `gateway` and `name_server` can be empty.
- With `automatic = true` the router gives them again, and none can be set.
- `wifi` is only read: its fixed address belongs to [each network](#a-fixed-address).

| Error of the flush | When |
|---|---|
| `ERROR_BAD_REQUEST` | an address that isn't IPv4 in numbers; a `prefix` out of range; `address` or `prefix` missing; an address set while `automatic` is true; another type |
| `ERROR_NOT_SUPPORTED` | `connected`, or a key is removed or moved |
| `ERROR_NOT_FOUND` | another key |
| `ERROR_GONE` | the network's driver isn't working |

Of `wifi`, setting any key is `ERROR_FILE_READ_ONLY`. Without a driver the folder is empty.

## The computer's name and clock

`/net/settings` is a database, kept through restarts:

| Key | At first | |
|---|---|---|
| `name` | `two-of-hearts` | what the router is told: 1 to 63 letters, digits and hyphens, without a hyphen at either end. [On the Nano](#on-the-nano) at most 32 |
| `set_clock` | true | sets the [clock from the internet](#the-clock-from-the-internet) |
| `clock_server` | `pool.ntp.org` | who is asked for the time: a name or address, which can have a port. Without one it is 123 |

- The router hears a new name the next time that an interface asks it for an address. Whether other computers then
  find this one by its name depends on the router.
- A wrong value, or another type, is `ERROR_BAD_REQUEST`, and then nothing of that flush counts. Removing a key is
  `ERROR_NOT_SUPPORTED`.

These and Ethernet's address are [saved](settings.md) in `/settings/system`, in `net`: `name`, `set_clock`, `clock_server`,
`ethernet_address` (empty: automatic), `ethernet_prefix`, `ethernet_gateway` and `ethernet_name_server`. A change made
there counts at the next start. If one is wrong, a line in the log says so and its default counts; if it is one of
Ethernet's, the address is automatic.

## The clock from the internet

While `set_clock` is true, the kernel asks `clock_server` for the time with NTP, and sets [`/dev/clock`](system.md#devclock):

- as soon as an interface gets an address, and then every 24 hours;
- at once when `set_clock` becomes true or `clock_server` changes.

If it fails, it asks again after 1 minute, then 2, 4 and so on, at most an hour. It waits at most 5 s to find the server and
5 s for the answer.

An answer counts only if it is of a server that knows the time, repeats the random number of the question, and is after
2026-01-01. Half of the time that the question and the answer took on the way is added.

```
clock: set by pool.ntp.org, 1.250 s forward
clock: ERROR: not set by pool.ntp.org: took too long
```

The log has only the first failure until it works again. The part `net` always has the last one, in `clock_error`, and in
`clock_set` when the clock was last set, or `never`.

Tests ask nobody: an [empty start](emulator.md#how-a-test-runs) and the emulator's option [`--no-net-clock`](emulator.md#options) turn it
off, whatever the settings say.

## Wi-Fi

`/net/wifi` is there as long as the computer has a Wi-Fi device, and has three databases:

| Path | |
|---|---|
| `/net/wifi/nearby` | the networks in range; only read |
| `/net/wifi/known` | those that the computer joins; adding one joins it |
| `/net/wifi/settings` | the radio |

### Joining a network

A program adds the network to `known`, and follows its `state`. This one waits until it is over:

```c fragment
static Error join(const char *password)
{
    Database *known;
    Stream *changes;
    char state[16];

    Error e = db_open("/net/wifi/known", OPEN_WRITE, &known, NULL, 0);
    if (e != OK)
        return e; /* ERROR_FILE_NOT_FOUND: there is no Wi-Fi */
    e = db_subscribe(known, "home", &changes);
    if (e != OK) {
        db_abandon(known);
        return e;
    }
    db_set_empty(known, "home", DB_OBJECT);
    db_set_text(known, "home/password", password); /* not for an open network */
    e = db_flush(known);
    while (e == OK) {
        e = db_get_text(known, "home/state", state, sizeof state, NULL);
        if (e != OK || strcmp(state, "joining") != 0)
            break; /* "connected", or "failed", and "home/error" says why */
        e = stream_read(changes, NULL, 0, NULL, FOREVER);
    }
    stream_close(changes);
    db_abandon(known);
    return e;
}
```

- The flush returns at once, and the computer leaves the network that it was on. If the new one can't be joined, it
  goes back.
- A wrong password is only believed after 3 tries, since a weak signal looks the same. A network that isn't in range
  fails at once, and one that doesn't answer after 35 s.
- To set `password` again, or to add the network again, is to join it with another password. The old one is kept
  until the new one works.
- One that failed the first time stays there until it is removed, and isn't tried again by itself. When a ninth fails,
  the oldest of them goes.
- To remove a network is to forget it. If it is being joined, that is given up; if it is connected, it is left, and
  another known one is joined.
- A name has 1 to 32 bytes of text. As in any key, a `/` in it is written `~1`, and a `~` is `~0`.

| Key of a network | |
|---|---|
| `password` | only to set, up to 63 bytes; without it, or empty, the network is open. Reading it is `ERROR_NOT_FOUND`, and it isn't listed |
| `state` | `joining`, `connected`, `away`, or `failed` |
| `error` | why, as text, such as `wrong password`. Only when `failed` |
| `saved` | whether all of this will be there after a restart: see [below](#what-is-saved) |
| `signal` | in dBm: -40 is strong, -90 almost nothing. Only when `connected` |
| `address`, `gateway`, `name_server`, `prefix` | its [fixed address](#a-fixed-address). Only what it has |

`failed` is only of a first join or of a new password. A network that worked and can't be joined now is `away`. One
whose new password failed is `failed` until the old one connects it again.

| Error of the flush | When |
|---|---|
| `ERROR_BAD_REQUEST` | a name or password that is too long, or a name that is empty, not UTF-8, or with control characters; another key or type; two networks to join in one flush; a fixed address that isn't right; or the radio is off |
| `ERROR_IN_USE` | another first join, or one with a new password, isn't over |
| `ERROR_NO_MEMORY` | there are 32 already |
| `ERROR_NOT_FOUND` | a value or a removal of a network that isn't there |
| `ERROR_NOT_SUPPORTED` | one is moved |
| `ERROR_GONE` | the Wi-Fi's driver isn't working |

After an error nothing of the flush was done.

### What is saved

A network is saved in [`/settings/secrets`](settings.md#the-secrets) once it was joined, so a wrong password never is.
A new password too: until it works, the old one stays there. A change of the address is saved at once, and a removal.

```
[wifi.home]
password = "very hidden"
address = "10.0.0.50"
prefix = 24
gateway = "10.0.0.1"
name_server = "10.0.0.1"
```

- `saved` is false until that is done, a moment after `state` is `connected`. Who subscribed is told.
- If it can't be saved, since there is no card or it is full, the network works all the same: `saved` stays false, and
  the log says why. It is tried again only at the next change of that network.
- If a removal can't be saved, the network may be back at the next start. The log says so.
- The file is read once, when the computer starts. A change made there by hand counts at the next start.
- A network there with a value that isn't right is ignored, and the log says which. It stays in the file. Without
  `prefix`, it is 24.

### A fixed address

The router gives the address, unless the network has one of its own:

```c fragment
db_set_text(known, "home/address", "10.0.0.50");
db_set_int(known, "home/prefix", 24);
db_set_text(known, "home/gateway", "10.0.0.1");
db_set_text(known, "home/name_server", "10.0.0.1");
e = db_flush(known);
```

- They can come with a new network, in its first flush, or later. In the present network they count at once, which
  breaks the connections that go through it.
- `address` and `prefix`, from 1 to 30, are needed. `gateway` and `name_server` can be missing.
- To remove `address` is to let the router give it again. The other three go with it.
- They stay when the network gets another password. Each network has its own, and one flush can change several.
- `/net/interfaces/wifi` shows the address in use.

### Coming back

When the computer starts, loses its network, or the present one is removed, it searches for 4 s and joins the known
network with the strongest signal. If that fails, the next. If it finds none of them, it tries the last one that it used, since a hidden
network can't be found; after a restart it doesn't know which that was. Then it waits 1 s, 2, 4... up to 60 s, and searches again, for ever.

While it is connected, it doesn't look for a stronger one.

### Nearby networks

The computer searches as long as somebody has `/net/wifi/nearby` open, also only to [subscribe](database.md#db_subscribe). So at
first it is empty, and the networks come in some seconds. Each has its name as the key, with:

| Key | |
|---|---|
| `signal` | in dBm |
| `needs_password` | true or false |

- One goes away after 60 s without being heard. There are at most 64: then a new one takes the place of the one silent for longest.
- Networks without a name, or with one that can't be joined as above, aren't there.
- With the radio off it is empty.

### The radio

`/net/wifi/settings` is [saved](settings.md) in `/settings/system`, as `net/wifi_on` and `net/wifi_country`:

| Key | At first | |
|---|---|---|
| `on` | true | off: all known networks are `away` |
| `country` | empty | two capital letters, such as `BR`, which decide the channels allowed. Empty: not said |

- A new country counts at once: the radio goes off and on, and the network is joined again. An empty one counts
  after a restart.
- A first join that is cut by the radio going off, or by a restart of the driver, begins again after it.

A wrong value is `ERROR_BAD_REQUEST`, another key `ERROR_NOT_FOUND`, and removing one `ERROR_NOT_SUPPORTED`.

## Errors

Of opens, reads and writes. Those of creating are [above](#creating-a-connection-or-server).

| Error | When |
|---|---|
| `ERROR_FILE_BAD_NAME` | the address isn't written as above, has no port, or has one in `/net/names` or `/net/ping`; or a server's port isn't right |
| `ERROR_NETWORK_PORT_IN_USE` | another server has the port, or something else has that of a connection's `from` |
| `ERROR_GONE` | somebody removed the connection or server |
| `ERROR_BAD_REQUEST` | a write after `sending = false`, or of too much data for a ping or a UDP message; the address of a connection's `from` isn't this computer's |
| `ERROR_NETWORK_NONE` | no network is connected |
| `ERROR_NETWORK_NOT_FOUND` | there is no such name, or the address has none |
| `ERROR_NETWORK_REFUSED` | the other computer is there, but nobody has that port |
| `ERROR_NETWORK_UNREACHABLE` | there is no way to it |
| `ERROR_NETWORK_CONNECTION_LOST` | it was open and broke, or the network's driver stopped |
| `ERROR_TIME_LIMIT` | the limit of the open, read or write passed |
| `ERROR_NO_MEMORY` | also when there are 32 connections already |
| `ERROR_IN_USE` | somebody has this `data` open |
| `ERROR_FILE_EXISTS` | it was opened with `OPEN_NEW` |

## On the Nano

All of this works there over its Wi-Fi, but for:

- `name` in `/net/settings` has at most 32 letters. A longer one is `ERROR_BAD_REQUEST`.
- `/net/names/` and an address is `ERROR_NOT_SUPPORTED`.
- There is no Ethernet yet: `/net/interfaces/ethernet` is never connected.

How long things take, near the access point:

| | |
|---|---|
| Joining a network | 2.9 s, and the address 1 s later |
| A wrong password | 26 s, which are 3 tries. One under 8 letters is told at once |
| The clock, once there is an address | 0.1 s |
| After a start, until a known network is joined | 9 s: 2 for the C6, 4 of searching, 3 of joining |
| The same after the C6 was restarted | 9 s. Open connections give "connection lost" within 0.05 s |
| A connection to the router, opened and closed | 7 ms |

Through `/net` the data goes at 3.5 MB/s from the Nano and 4.7 to it, averages of nine runs. The driver alone, in turns
with them, had 3.8 and 4.7 ([`make nano-speed ARGS=--net`](nano.md#the-networks-speed)). 60 connections opened and closed
leave the internal memory as it was.

## Looking

The [part](parts.md) `net` has the list `connections`, of TCP and UDP, servers too, with the name, protocol, state,
addresses, port, program, bytes sent and received, and UDP messages ignored of each; how many are open, `connections_open`; and how many names are being looked up, `searches`. In kshell:
`show net`. It also has the list `interfaces`, and `name`, `set_clock` and `clock_server`, which can be changed there
too, as in `set net.name kitchen`; and `clock_set` and `clock_error`, of the
[clock from the internet](#the-clock-from-the-internet).

Of Wi-Fi it has `wifi_on` and `wifi_country`, which can be changed; `wifi_state` (`off`, `idle`, `choosing`, `joining`,
`connected` or `waiting`); `wifi_network`, the one that is being joined or is connected; and the lists `wifi_nearby` and
`wifi_known`. The log tells each network that is joined, lost or refused. A password is in none of them.

## Inside

| File | |
|---|---|
| `net.c` | the folders, the driver's events, the thread and the part |
| `address.c` | addresses to text and back |
| `search.c` | looks up names and addresses, for all of `net` |
| `names.c` | `/net/names` |
| `ping.c` | `/net/ping` |
| `entry.c` | what connections and servers share, of TCP and UDP: the list, names, folders, time limits, and how they end |
| `begin.c` | how each of them begins: its place in the list, the lookup of the name, the port |
| `connection.c` | the TCP connections, visitors too, with their `data` and `settings` |
| `server.c` | the TCP servers, with their `data`, and the accepting of visitors |
| `udp.c` | the UDP clients and servers, with their `data`, and the answers of a server |
| `interfaces.c` | `/net/interfaces`, and Ethernet's fixed address |
| `fixed-address.c` | what is right for a fixed address, of Ethernet or a Wi-Fi network |
| `net-settings.c` | `/net/settings` |
| `net-clock.c` | the clock from the internet: its thread, and the NTP packets |
| `wifi.c` | `/net/wifi`, and the thread `net-wifi`, which joins networks |
| `wifi-known.c` | `/net/wifi/known` |
| `wifi-saved.c` | the known networks in `/settings/secrets` |
| `wifi-nearby.c` | `/net/wifi/nearby` |
| `wifi-settings.c` | `/net/wifi/settings` |
| `changes.c` | what programs create and remove in `connections` |
| `internal.h` | what these files share |

- `net_lock` covers all states and lists. It is never held during a call to the driver, since the
  [events](drivers.md#networkh) come with the driver's own lock held, and take `net_lock`.
- Each connection also has the lock `calling`, held during the driver's calls about it, so that none is made for one
  that is being closed. It is taken before `net_lock`, and never in an event.
- An event only notes what happened and wakes who waits. The thread `net` does the rest: the next name to look up,
  the next address to try, the visitors to accept, the ends after 30 s, the names that took too long, the interfaces
  that changed. It starts when there are both a driver and the saved settings, or before that with the first
  connection, server, name, ping or look at an interface, or when `connections` is opened to write. Reads and writes call the
  driver in the program's own thread.
- An entry counts its users: the list, each of its resources that is open, and the thread while it works on it. It
  is freed after the last. Ending it takes it out of the list, whoever still uses it.
- A visitor is in the list before the driver is asked for it, without a name, so that no event is lost.
- The driver gets a number for each address that is tried, each search and each ping, never used again. A late event
  so finds nobody.
- When the driver goes away, its pointers are forgotten under `net_lock`, in the same moment in which a call would
  ask for the driver. An old pointer so never reaches a new driver.
- The driver can't say whether there is something to read without giving it. `res_wait` so takes 1 byte, which is
  kept for the next read. Of UDP it takes a whole message, which so also stays when the memory is too small.
- All that is written through a UDP port, by its answers too, takes turns in its `calling`. When the driver has room
  again, all that wait are woken.
- A driver that starts is told the computer's name first and then Ethernet's address, by the thread, so that the name
  goes with the first question to the router. The same when the settings are ready.
- What the interfaces show is what the driver last told. It is asked again at each open, after its event, and after a
  change of Ethernet's address. Who subscribed is told of what is different from the last time.
- The clock's thread, `net-clock`, uses `/net/udp` and `/dev/clock` as a program would. The thread `net` starts it the
  first time that there is somebody to ask. An answer that comes after the settings changed is thrown away.
- The driver looks up few names at once, 4 on the Nano. The others wait in `search.c`.
- Only the first network driver is used, and the first of Wi-Fi. The log tells of another.
- Wi-Fi has a thread of its own, `net-wifi`, since it saves on the card, and connections mustn't wait for that. It
  starts when there are both a device and the saved settings. It alone calls the driver, but for the signal; events and
  programs only change the state, under `net_lock`, and wake it.
- Before each join the thread calls `wifi_leave`, so that a late event of the network before isn't taken for one of the new
  one, and gives the driver the address of the new one, or asks for an automatic one. It gives it again when the
  address changes, and when the network's driver restarts, which forgets it.
- One search serves `nearby` and the choice of a known network.
- `wifi-saved.c` writes without `net_lock`, after all else that the thread has to do. A network that is removed is kept
  aside until it is out of the file too; one that changes while it is written is written again.
- The passwords are only in the module's memory, which is cleared before it is freed, and so are the copies made to read
  and write the file.

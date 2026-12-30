# Network connections

`/net`, by the module `net` (`kernel/net/`): programs reach other computers by path, and see every connection there.
Today only TCP connections that a program starts. Servers, UDP, names, ping and Wi-Fi aren't built yet.

- [Connecting](#connecting)
- [Addresses](#addresses)
- [Reading and writing](#reading-and-writing)
- [The connections that there are](#the-connections-that-there-are)
- [Errors](#errors)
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
- Each open makes another connection, also to the same address. There can be 32 in the whole computer.
- A name may have several addresses. They are tried one after the other, IPv4 first, 8 at most. If none works, the
  error is that of the last one.
- `stream_close` ends the connection. So does the end of the program.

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

`/net/tcp/connections` is a [folder](folder.md) with one folder for each connection. Its name is the lowest free
number:

```
/net/tcp/connections/1/data        the stream
/net/tcp/connections/1/settings    a database about it
```

`data` opens only once, and whoever connected has it: for others it is `ERROR_IN_USE`. `settings` can be opened by
anyone, and is only read:

| Key | |
|---|---|
| `state` | `connecting`, `open`, `ended` or `failed` |
| `error` | why, in words. Only when it failed |
| `from` | this computer's address and port. Missing until it is open |
| `to` | what the program asked for |
| `address` | the address of `to` in use, or being tried. Missing while the name is looked up |
| `program` | the number of the program, 0 for the kernel |
| `keepalive`, `no_delay` | false |
| `sending` | true until it ends |

- Who [subscribes](database.md#db_subscribe) to `settings`, or to the folder, is told of each change.
- A connection leaves the folder when its stream is closed. A `settings` that is still open then says `ended`.

## Errors

| Error | When |
|---|---|
| `ERROR_FILE_BAD_NAME` | the address isn't written as above, or has no port |
| `ERROR_NETWORK_NONE` | no network is connected |
| `ERROR_NETWORK_NOT_FOUND` | there is no such name |
| `ERROR_NETWORK_REFUSED` | the other computer is there, but nobody has that port |
| `ERROR_NETWORK_UNREACHABLE` | there is no way to it |
| `ERROR_NETWORK_CONNECTION_LOST` | it was open and broke, or the network's driver stopped |
| `ERROR_TIME_LIMIT` | the limit of the open, read or write passed |
| `ERROR_NO_MEMORY` | also when there are 32 connections already |
| `ERROR_IN_USE` | somebody has this `data` open |
| `ERROR_FILE_EXISTS` | it was opened with `OPEN_NEW` |

## Looking

The [part](parts.md) `net` has the list `connections`, with the name, state, addresses, program, and bytes sent and
received of each; how many are open, `connections_open`; and how many names are being looked up, `searches`. In kshell:
`show net`.

## Inside

| File | |
|---|---|
| `net.c` | the folders, the driver's events, the thread and the part |
| `address.c` | addresses to text and back |
| `search.c` | looks up names, for all of `net` |
| `connection.c` | the connections, with their `data` and `settings` |
| `internal.h` | what these files share |

- `net_lock` covers all states and lists. It is never held during a call to the driver, since the
  [events](drivers.md#networkh) come with the driver's own lock held, and take `net_lock`.
- Each connection also has the lock `calling`, held during the driver's calls about it, so that none is made for one
  that is being closed. It is taken before `net_lock`, and never in an event.
- An event only notes what happened and wakes who waits. The thread `net` does the rest: the next name to look up,
  the next address to try. It starts with the first connection. Reads and writes call the driver in the program's
  own thread.
- The driver gets a number for each address that is tried, never used again. A late event so finds nobody.
- When the driver goes away, its pointers are forgotten under `net_lock`, in the same moment in which a call would
  ask for the driver. An old pointer so never reaches a new driver.
- The driver can't say whether there is something to read without giving it. `res_wait` so takes 1 byte, which is
  kept for the next read.
- The driver looks up few names at once, 4 on the Nano. The others wait in `search.c`.
- Only the first network driver is used. The log tells of another.

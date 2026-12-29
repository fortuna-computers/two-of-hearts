# `/net` on the Nano, and from a program (7.15j)

Goal: all of `/net` works on the board over real Wi-Fi, and a program uses it. After 7.15c to 7.15i, 5.10d and 7.8b5.

Decisions: `modules/kernel/net.md`; `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)".

## Code

- `set_name` in `platform/nano/network-interfaces.c`: remembered, and given with `esp_netif_set_hostname` to each interface that exists, and to one that comes later (`network_interface_set`), before it asks for an address. IDF's own limit for a hostname may be 32 bytes: look, and if so `ERROR_BAD_REQUEST` above it, said in `drivers.md`.
- Anything in `kernel/net` that the real driver shows to be wrong.

## A program

`test/programs/net-client.c` and `net-server.c`, with the calls for programs: a client by the short way; one that creates `page1`, waits with `res_wait`, ends its sending side and reads the rest; a server with two visitors at once. One that crashes with connections open: they are gone from `/net/tcp/connections`. `program` in `settings` is its number. On both platforms, against each other on 127.0.0.1.

## On the board

`test/nano/net.c`, `fresh`, split if over 30 s, with the network of 5.10d's test (`bringup/wifi/network.txt`; without the file it is skipped, and says so):

- Joined through `/net/wifi/known`; the address in `/net/interfaces/wifi`; a wrong password: how long the three tries take. The board's own secrets are put back at the end.
- The names of `example.com`; its first line of an answer at port 80; `ping` of the router; the clock set by the real server (without internet: said, not failed).
- 1 MB each way against the PC (`network-speed.md` has the script), every byte checked, and the speed beside that of 5.10e: the module's cost. Over 10% slower: report it, don't tune.
- 20 connections one after another and 10 at once; the free memory is the same after.
- `do c6 restart` with a connection open and a reader waiting: the error, and Wi-Fi comes back by itself.
- `/net/names/<address>`: not supported.

All of the board's tests, `make test-all`.

**By hand, for Andre**, put in `STATUS.md`: whether the router shows `two-of-hearts`, and whether `ping two-of-hearts` works from the PC; the access point switched off and on.

## Documents

`doc/internals/nano.md` "Network": the name, times, the speed. `doc/internals/net.md` where the board differs. `STATUS.md`: `net` is done, but for 7.29. OPEN_QUESTIONS "A wrong Wi-Fi password or a weak signal?": what the three tries gave.

# The clock from the internet (7.15h)

Goal: the kernel sets `/dev/clock` with NTP. After 7.15d, 7.15f and 7.9b.

Decisions: `modules/kernel/net.md` "The kernel sets the clock from the internet", "The plan of `net`".

## How (`kernel/net/clock.c`)

A thread, `net-clock`, that uses only the calls that a program has: `stream_open("/net/udp/pool.ntp.org:123")`, one write, one read, and `db_open("/dev/clock")` to set `time_us`. So nothing new between modules.

- **When**: an interface got an address, and nothing was set since; then each 24 h. If it fails: after 1 minute, 2, 4... up to 1 hour. A network that comes back starts at once. `set_clock` false: it sleeps; set to true, or a new `clock_server`: at once.
- **The question**: 48 bytes, version 4, mode 3, with a random number in place of our time (`random_bytes`), which the answer repeats. 5 s to open, 5 s for the answer.
- **The answer** counts only if: 48 bytes or more, mode 4, the random number is the same, stratum 1 to 15, the leap bits aren't 3, and the time is after 2026-01-01. Otherwise it is a failure, with its reason in the log.
- **The time**: the server's time of sending, plus half of the way (our wait less the server's time between receiving and sending), measured with `time_now_us`. Seconds of NTP below 2^31 are after 2036.
- The log: `clock: set by pool.ntp.org, 1.250 s forward`; failures once until it works again.
- `clock_server` may have a port, `10.0.0.5:1123`; without one, 123.
- The part `net` gets the values `clock_set` (when, or never) and `clock_error`.

**Tests must not ask the internet**: the builds of tests, and `make run` in the scripts of tests, start with it off (find how the test build differs today; if there is no such way, an option of the emulator, `--no-net-clock`). A test turns it on with its own server.

## Tests

- `test/kernel/net-clock-packet.c`, both: making and reading packets alone: each refusal, 2036 on both sides, the way there and back, a known packet.
- `test/pc/net-clock.c`: an NTP server of the test on 127.0.0.1: the clock is set and `trusted`; one that doesn't answer, one that answers wrong, then right (the waits given by the test); off; the server changed; the network comes back.

`make test-all`.

## Documents

`doc/internals/net.md`, `system.md` and `clock.md` (who sets the clock). `doc/user/settings.md`: `set_clock`, `clock_server`. `emulator.md`. Code map.

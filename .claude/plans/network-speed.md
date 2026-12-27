# The network's speed through the OS (5.10e)

Goal: how fast the driver `network` is over Wi-Fi, with every byte checked, against this Raspberry Pi. By hand, not in the list of tests. After 5.10d.

Decisions: `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)": the speed is only reported.

## Steps

1. `test/nano/network-speed.c`, with the mark `skip` in `test/tests.txt` if the list can have it and still build it; otherwise give the mark's code a new one, `by-hand`, and describe it in `nano.md` "Tests". It joins the network of `bringup/wifi/network.txt`, logs its address, and serves the protocol of `bringup/wifi/main/server.c` (commands on port 5000, data on 5001, the same table) through `network.h` and `wifi.h` only. It ends with a command, or after 5 minutes.
2. `test/nano/network-speed.py`: starts the test over the PC link, finds the address in the log, and measures. Import what it can from `bringup/wifi/pc.py`; that file may be changed only so that it can be imported, and `make wifi` must still work.
3. `make nano-speed`: send, receive, both, 10 s each, and 50 pings from the Pi while idle and while sending. MB/s, wrong bytes, ping average and worst, free internal RAM at the lowest (`heap_caps_get_minimum_free_size`).
4. `RESULT: ok` when no byte is wrong and no connection was lost, whatever the speed.
5. Run `make wifi` in the same hour, for comparison. If the OS is slower than 70% of it in a direction, look for the reason with one change at a time: how often `tcp_recved` is called, the size of the pieces, the priority of the reading thread. At most an hour; then report the numbers.

## Tests

`make nano-speed`, three times. One changed byte (`--damage`, as in `pc.py`) must be counted as exactly one. Then the board's tests.

## Documents

- `design.md` "Radio", "Wi-Fi": the numbers, marked "measured", beside those of `make wifi`. OPEN_QUESTIONS "The Wi-Fi alone is slower to the Nano than before": what these runs add.
- `doc/internals/nano.md` "Tests": the command.

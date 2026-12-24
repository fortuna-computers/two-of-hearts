# Wi-Fi (2.4b2)

**Goal:** through the C6, the Nano finds Andre's network, connects, gets an address and exchanges data with this Raspberry Pi through the router, without errors; we learn how fast.

After 2.4b1: the C6 must run firmware 3.1.0.

## Decisions

`DECISIONS.md`, "How Wi-Fi is tested (2.4b2)" and "Radio software: Espressif's esp_hosted (2.4)".

## What the library and the network impose

- IDF 6.1.1 already has the remote Wi-Fi (`CONFIG_ESP_WIFI_REMOTE_IN_IDF`, on in `bringup/c6`): the normal `esp_wifi.h` calls work on the P4, and no new dependency is needed.
- The C6 has only 2.4 GHz. Seen from the Pi (2026-12-23), the network has two access points there, both on channel 11, strong and WPA2. The Pi itself is on 5 GHz at 540 Mbit/s.
- By default Wi-Fi settings, password included, are saved in the C6's flash: call `esp_wifi_set_storage(WIFI_STORAGE_RAM)`.
- By default the radio sleeps between beacons, which slows the answers: `esp_wifi_set_ps(WIFI_PS_NONE)` for this test.
- Network tasks stay on core 0, because core 1 will be the video's.

## Preparation (Andre, once)

`bringup/wifi/network.txt`, two lines: the network's name, then the password. Git ignores it. **Claude never opens or prints it**, and checks only that it exists.

## Steps

New firmware `bringup/wifi`. Don't change the other test folders.

1. **Project files** as in `bringup/c6`, `esp_hosted` at 3.1.0. First of all, add `bringup/wifi/network.txt` to `.gitignore` and check it with `git check-ignore`. The file is embedded (`EMBED_TXTFILES`); if it is missing, CMake stops with a message saying what goes in it. `sdkconfig.defaults`: those of `bringup/c6`, `CONFIG_ESP_HOSTED_HOST_FEAT_WIFI=y`, `CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU0=y`, and the `WIFI_RMT` and `LWIP` lines of the library's `examples/wifi/iperf/mcu_host/sdkconfig.defaults.esp32p4`. Leave out that example's watchdog and PHY debug options. A larger app area if needed (`CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y`). Check in the generated `sdkconfig` that all took.
2. **`net.c`/`net.h`**: start and scan, connect, disconnect. NVS, event loop, netif, `eh_host_init()`, `eh_host_connect_to_slave()`, `esp_wifi_init()`, station mode. Refuse to go on unless the C6 says 3.1.0. Model: the library's `examples/wifi/sta/mcu_host`, minus the line that prints the password.
3. **Smoke test**: scan and print how many networks there are, and for Andre's each access point's channel, signal and security. Then connect, choosing the strongest (`WIFI_ALL_CHANNEL_SCAN`, `WIFI_CONNECT_AP_BY_SIGNAL`), at least WPA2, and wait 20 s at most for an address. Print the time it took, the signal, the channel, the Wi-Fi generation (`esp_wifi_sta_get_ap_info`) and the free internal RAM before and after the start. A refusal prints its reason number, and says so in words when it is a wrong password. **Develop up to here first and run it. If it fails, report to Andre and stop.**
4. **Three connections in a row**: disconnect, connect, address, each with its time.
5. **The data**, the same scheme as the Ethernet test: a table of 262,139 bytes (a prime) of xorshift noise from a fixed seed, in PSRAM, byte n of a stream being `table[n % size]`. Both sides build it and compare its CRC32 first; the receiver compares every byte. If 2.8a is already done, take the code from `bringup/eth`; if not, `.claude/plans/eth.md`, steps 4 to 6, has the details. Copy it, don't share it: each test stands alone (DECISIONS "One small firmware per hardware test").
6. **`server.c`**: TCP port 5000 for commands, one line each: `TABLE` (answers the CRC) and `RUN <send|receive|both> <seconds>`. It answers `GO`, the Pi connects to port 5001, and at the end `DONE <sent> <received> <wrong>`. Each sender stops by the clock and closes its half; the receiver reads to the end. Timeouts on every socket. A Wi-Fi disconnection during a run is counted and fails the test, even if it reconnects.
7. **`bringup/wifi/pc.py`**, run by a new Makefile target, `make wifi`, with IDF's Python. It imports `reset()` from `log.py`, copies the serial log in a thread and takes the Nano's address from it. Then:
   - `ping -c 20 -i 0.2`: print losses and times; only reported.
   - send, receive, both: 10 s each. Per run and direction: MB, MB/s, wrong bytes; what one side sent must be what the other received.
   - `RESULT: ok` (exit 0) with three connections, no wrong byte, no lost connection and at least 2 MB/s in each single direction. "Both" must be right, but its speed is only reported.

## Tests

Hold `TEST.lock` while a command runs.

1. `make build T=wifi`, `make flash T=wifi`, `make wifi`: `RESULT: ok`, twice.
2. The checker: an option of `pc.py` that changes one byte of what it sends; the Nano must count exactly one, and the result be `failed`.
3. A wrong password, by a build option that adds a letter to it in RAM (never by editing `network.txt`): a clear message, `RESULT: failed`, no hang and no restart.
4. The password isn't in the log: Andre looks, or a script that compares and prints only yes or no.
5. `git status` doesn't list `network.txt`.

If a direction is under 2 MB/s, note the signal and the Wi-Fi generation, repeat once at another hour or place, and report the numbers: Andre decides. If data is wrong or the link to the C6 fails, first use the library's raw throughput test (`docs/troubleshooting.md`, section 2), which leaves Wi-Fi out.

## What stays open

- The 2 MB/s minimum is Claude's estimate, not Espressif's figure.
- With the video and the card: 2.4d. The internet, 5 GHz (the C6 has none) and roaming between access points: not tested.

## When done

- `.claude/design.md`, "Radio": the speeds, connection time, RAM used and the settings needed, marked "measured". `TASKS_DONE.md`, and delete this plan, in the same commit. No `doc/` pages.

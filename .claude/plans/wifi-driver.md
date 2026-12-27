# Nano: the drivers `c6` and `wifi` (5.10d)

Goal: the OS searches and joins Wi-Fi networks, and the driver `network` works over them. After 5.10a and 5.10c.

Decisions: `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)"; DECISIONS "Radio software: Espressif's esp_hosted (2.4)". Interface: `kernel/devices/wifi.h`, `doc/internals/drivers.md` "wifi.h". What works is in `bringup/wifi/main/net.c`: start there. Read first what 5.10a found (`design.md` "Radio", "Stopping").

## Build

- `espressif/esp_hosted` `==3.1.0` in the `idf_component.yml` of both IDF projects, as 5.7b's plan does for USB (one file, a symbolic link; if it exists already, add the line). `NANO_REQUIRES`: `esp_hosted`, `esp_wifi`.
- From `bringup/wifi/sdkconfig.defaults`: the `ESP_HOSTED` and `WIFI_RMT` lines, with their comments.
- The library's log: `eh_wifi` at WARN, or it prints the network's name.

## `platform/nano/c6.c`: the driver `c6` (`DEVICE_NONE`)

- `start` makes the thread `c6` and returns at once: the C6 takes 1.9 s. The thread connects, checks the version, and calls `wifi_c6_ready()`. `bt` (5.8) will get a call of its own.
- Another version than 3.1.0, or none told: the log says `the C6 has firmware X, not 3.1.0: run bringup/c6-update`, then as a failed connection.
- A failed connection: `driver_ask_restart(&c6_driver)`. The second failure within 60 s makes the driver fail, by the common rule.
- A dead link (`EH_HOST_EVENT_TRANSPORT_FAILURE`, and `EH_HOST_EVENT_CP_INIT` when we didn't start the C6 just now): `driver_ask_restart`. An event during our own start or stop doesn't count.
- `stop`: waits for the thread's connection to end, then `eh_host_deinit` in a helper task, for at most 10 s. If it doesn't return: the log says that only a restart of the computer helps, and every later `start` answers `ERROR_NO_ANSWER`. If 5.10a found a way that avoids this, use it.
- Values: `state` (starting, ready, stuck), `firmware`, `restarts_failed` if useful.
- The SDMMC controller is shared with the card (slot 0, the `sd` driver of 5.6): never `sdmmc_host_deinit` from here.

## `platform/nano/wifi.c`: the driver `wifi`, which uses `c6`

- `start` makes the thread `wifi`. When `c6` is ready, before or after this start, the thread does `esp_netif_create_default_wifi_sta`, `esp_wifi_init`, `WIFI_STORAGE_RAM`, `WIFI_MODE_STA`, gives the netif to `network_interface_set`, and adds the device, "ESP32-C6 Wi-Fi". Try it without `nvs_flash_init`; if the library needs it, it doesn't disturb the driver `nvram` (the same call, the same partition), but say so there.
- **All requests to the C6 are made by the thread**, except `signal`: each may take up to 5 s if the C6 is dead. The calls check, note what is wanted, and wake it. A request that times out: `driver_ask_restart(&c6_driver)`.
- **IDF's events** only queue a copy for the thread. They never take our lock, or the library's event loop could wait for the thread that waits for the library.
- `wifi_lock` covers what is wanted and the state, never held during a request, held during our events. Each join has a number: an answer for an older one is ignored, so nothing comes after `leave`.
- `set_on`: `esp_wifi_start` with `WIFI_PS_NONE` after it; off is `esp_wifi_stop`. `set_country`: `esp_wifi_set_country_code(code, false)`, checked for two capital letters.
- **search**: `esp_wifi_scan_start` without waiting, again and again until the time is over. After each round, the access points with the same name become one `nearby_event`, with the strongest signal; no name (hidden), no event. The end waits for the first round to finish (about 3 s), so that every network came once. While joining, IDF refuses a scan: try again after the join.
- **join**: leaves the present network, sets name and password, connects. With a password: at least WPA2 (`WIFI_AUTH_WPA2_PSK`), `WPA3_SAE_PWE_BOTH`; without: open. All channels, the strongest access point.
  - Reasons 15, 204, 202 and 14 (`net.c`, `reason_words`): `ERROR_WIFI_WRONG_PASSWORD`; so does a password that WPA2 can't have (under 8 bytes). All else, and 30 s without an answer: `ERROR_WIFI_NOT_IN_RANGE`, with the reason's number in the log.
  - A disconnection that we asked for (leave, or a join that replaces another) is not an answer.
- **dropped**: a disconnection after joining. The driver doesn't try again.
- Values: `on`, `joined`, `searching`, `signal` (of the last answer), `channel`. The network's name in the log and values, as the emulator does; never a password, also not in an error.

## Steps

1. The build and `c6` alone; `do c6 restart` 5 times over the PC link. **If the link can't come up in the OS, though 5.10a worked, stop and report.**
2. `wifi`: on, search. 3. Join, leave, drop, with `network`. 4. The test. 5. Internal RAM before, after start and after joining, in the decision entry.

## Test: `test/nano/wifi.c`

`wifi`, `fresh`. Must take under 30 s, the limit of a test: split in `wifi:search`, `wifi:join`, `wifi:restart` if needed.

- Name and password: `bringup/wifi/network.txt`, put into the test build only (`EMBED_TXTFILES`, as `bringup/wifi/main/CMakeLists.txt`). Without the file the build goes on, and the test logs that it was skipped and passes. Check that the daily build never has it: `grep` the password in its `.bin`.
- Radio off: calls refused. Search of 4 s: our network is found, once for each name and round, and the search ends once.
- Join a name that doesn't exist: "not in range". A wrong password: refused (8.7 s in 2.4b2). The right one: joined, then an address in the interface `wifi`.
- Ping the gateway; look up `example.com`; connect to it at port 80 and get the first line of an answer. These need the internet: if the gateway answers but the name doesn't, say so and don't fail.
- `leave` with a connection open: it breaks at once, the interface is disconnected, no `dropped_event`.
- `driver_restart(&c6_driver)`: `wifi` comes back, off; join again. The free internal RAM is the same after two of these, within 2 KB.

Then all of the board's tests, and `make test-all`. The whole list must stay under its 5 minutes.

## Documents

- `doc/internals/nano.md`: sections "The C6" and "Wi-Fi": when it appears, the firmware, security accepted, the values, the first build's download, the test's file.
- `doc/internals/drivers.md` "wifi.h" only if something there is wrong. `drivers.md`, Code map. `design.md` "Radio": what was measured.

## Open

- A wrong password and a very weak signal can give the same reason (15). Provisional: "wrong password". In OPEN_QUESTIONS.

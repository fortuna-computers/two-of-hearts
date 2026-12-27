# Trial: stopping and restarting the link to the C6 (5.10a)

Goal: know whether `esp_hosted` can be stopped and started again without restarting the board, also with a C6 that no longer answers. The driver `c6` (5.10d) depends on it. **It ends with a report to Andre.** Whatever comes out, 5.10d can go on: its plan has both cases.

Decisions: `modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)".

## What is known

- 2.4a: after a failed connection (a wrong D0 pin) `eh_host_deinit()` never returned (`design.md` "Radio"; DECISIONS "`bringup/c6` doesn't stop the library after a failure").
- Read in `esp_hosted` 3.1.0, not tried: `eh_host_bus_deinit` (`eh_host_bus_sdio.c:2298`) takes the bus lock without a limit, cancels the reading task by force, and waits for the other three without a limit. So a task that is stuck, or that died holding the lock, hangs it.
- `eh_host_init` after a failed `eh_host_init` always answers the old error. After a failed `eh_host_connect_to_slave`, only `eh_host_deinit` clears the failure.
- A dead link posts `EH_HOST_EVENT_TRANSPORT_FAILURE`; a request (RPC) gives up after 5 s (`CONFIG_ESP_HOSTED_HOST_RPC_TIMEOUT_MS`).

## Steps

New firmware `bringup/c6-restart`, from `bringup/c6` and the Wi-Fi start of `bringup/wifi/main/net.c`, without joining any network. Don't change the other folders. Read the library's source of the exact version in `managed_components` first.

`eh_host_deinit` always runs in a task of its own, and the main one waits at most 10 s: a hang is a result, not a hung test. After a hang, print the tasks and their states, and restart the board for the next case. Keep the case number over the restart in RTC memory (`RTC_NOINIT_ATTR`).

1. **Good link, 20 times:** init, connect, read the version, deinit. Times, and the free internal RAM after each round.
2. **With Wi-Fi, 10 times:** the same, with `esp_wifi_init`, start and one scan; then `esp_wifi_stop`, `esp_wifi_deinit`, deinit.
3. **The C6 dies while idle:** link up with Wi-Fi started, then our code holds GPIO 54, the C6's reset, at its active level (look it up in the library's configuration). Note what tells us, and after how long: the event, or a request's error. Then deinit, release the reset, and round 1 once.
4. **The C6 dies during a scan:** the same.
5. **A link that never comes up:** D0 on GPIO 24 (free) through `eh_host_sdio_set_config`, connect, deinit; then the right pins and round 1 once.
6. **With the card:** if a card is in the slot, mount it (slot 0, as `bringup/radio-together`), and read the same 4 MB before case 1, after case 1 and after case 3: same checksum.

If a case hangs, find in the source which wait it is. Try no more than one way around it from outside the library, such as releasing the reset before the deinit, so that the tasks get answers again. Never patch the library.

`RESULT: ok` when all the cases ran to an end, hung or not; one line per case says which.

## Tests

`scripts/board-lock.sh` while the board is in use. `make build T=c6-restart`, `make flash T=c6-restart`, `make log`, twice. Afterwards `bringup/c6` still passes, so the C6 is well.

## When done

- `design.md` "Radio", a line "Stopping": the results, marked "measured".
- `wifi-driver.md`: which of its two cases holds, and how a dead C6 is noticed.
- No `doc/` pages. Report to Andre: does each case restart, how long it takes, what is lost in RAM.

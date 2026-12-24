# Ethernet alone (2.8a)

**Goal:** the Nano exchanges data with this Raspberry Pi over a cable at 100 Mbit/s, without errors; it notices an unplugged cable, and gives GPIO 35 back to the BOOT button when Ethernet stops.

## Decisions

`DECISIONS.md`, "Ethernet driver in the tests: IDF's generic one (2.8)" and "How Ethernet is tested (2.8)".

## What the board and IDF impose

Read in IDF 6.1.1 (`components/esp_eth`) and Waveshare's documentation; nothing tried yet.

- **Pins**: `ETH_ESP32_EMAC_DEFAULT_CONFIG()` already has the Nano's for the P4 (`esp_eth_mac_esp.h:233`): MDC 31, MDIO 52, 50 MHz clock coming in on 50, TX_EN 49, TXD0 34, TXD1 35, CRS_DV 28, RXD0 29, RXD1 30. Another project's source has RXD0 and RXD1 swapped; Waveshare's table agrees with IDF. Only the PHY's reset must be set: `reset_gpio_num = 51` (the default is 5). None is used by the video.
- **PHY**: an IP101GRI, at address 1 according to Waveshare; leave `phy_addr` automatic and print what was found. Registers 2 and 3 should read 0x0243 and 0x0C54 (from memory; the last digit is the revision): maker (OUI) 0x90C3, model 5.
- **BOOT is on TXD1.** Nobody may press it while Ethernet runs: it shorts a pin that the P4 drives.
- `esp_eth_driver_uninstall()` doesn't delete the MAC and PHY objects. The MAC's `del()` is what resets the pins (`esp_eth_mac_esp.c:749`), so GPIO 35 is only free after it.
- The driver looks at the link every 2 s (`check_link_period_ms`): an unplugging shorter than that may go unseen.
- lwIP's default TCP window (5760 bytes) is far too small for this speed.
- Everything of the network stays on core 0, because core 1 will be the video's: `ETH_MAC_FLAG_PIN_TO_CORE` in the MAC's flags, installed from core 0; `CONFIG_LWIP_TCPIP_TASK_AFFINITY_CPU0=y`; our own tasks pinned.

## Preparation (Andre, once)

An ordinary Ethernet cable from the Nano to the Pi's port; the Type-C cable stays. Then:

```
sudo nmcli connection add type ethernet ifname eth0 con-name nano ipv4.method manual ipv4.addresses 10.42.0.1/24 ipv4.never-default yes ipv6.method disabled
```

`sudo nmcli connection delete nano` removes it, and must be run before `eth0` is ever plugged into a router. A session never runs either by itself: it asks Andre. The script checks that `eth0` has 10.42.0.1 and prints the command if not.

## Steps

New firmware `bringup/eth`. Don't change the other test folders.

1. **Project files** as in `bringup/sd`. Requires `esp_eth`, `esp_netif`, `esp_event`, `lwip`, `esp_driver_gpio`, `esp_timer`. Its own `sdkconfig.defaults`: the affinity above, `CONFIG_LWIP_TCP_WND_DEFAULT=65535`, `CONFIG_LWIP_TCP_SND_BUF_DEFAULT=65535`, `CONFIG_LWIP_TCP_RECVMBOX_SIZE=64`. The Makefile passes only `sdkconfig.common`, through the environment: in `CMakeLists.txt`, before including `project.cmake`, `set(SDKCONFIG_DEFAULTS ...)` with both files, `../sdkconfig.common` first. Check in the generated `sdkconfig` that all of them took.
2. **`net.c`/`net.h`**: start and stop Ethernet. Start: event loop and netif, MAC, `esp_eth_phy_new_generic()`, driver, `esp_eth_new_netif_glue()`, DHCP client stopped, fixed address 10.42.0.2/24, start. Stop: the reverse, with the glue, driver, MAC, PHY and netif all deleted. Print each link change, with speed and duplex. Model: `examples/ethernet/basic`.
3. **Smoke test**, before anything else: print the PHY's address and registers 2 and 3 (`ETH_CMD_READ_PHY_REG`), the MAC address, and the free internal RAM before and after the start. Then wait 10 s at most for a link, which must be 100 Mbit/s full duplex. **Develop up to here first and run it. If it fails, report to Andre and stop.** If the PHY answers but no link comes, read registers 0 and 1 (is auto-negotiation on?) before reporting; `ETH_CMD_S_AUTONEGO` turns it on.
4. **The data**: a table of 262,139 bytes (a prime, so that it lines up with no buffer) of xorshift noise from a fixed seed, in PSRAM. Byte n of a stream is `table[n % size]`. Both sides build it and compare its CRC32 first. The receiver compares each piece with the table, so nothing is generated during a run; a missing or repeated piece shows up as wrong bytes.
5. **`server.c`**: the Nano listens on two TCP ports. On 5000, one line per command: `TABLE` (answers the CRC), `RUN <send|receive|both> <seconds>`, `CABLE`, `STOP`. After `RUN` it answers `GO`, and the Pi opens the data connection on 5001; sending and receiving are separate tasks. Each sender stops by the clock and closes its half of the connection; the receiver reads to the end. Then the Nano answers `DONE <sent> <received> <wrong>`. Timeouts on every socket: a dead connection is an error, never a hang.
6. **`bringup/eth/pc.py`**, run by a new Makefile target, `make eth`, with IDF's Python. It imports `reset()` from `log.py`, copies the serial log in a thread, waits for the link, then:
   - `ping -c 20 -i 0.2`: no loss; print the times.
   - send, receive, both: 10 s each. Per run and direction: MB, MB/s, wrong bytes; what one side sent must be what the other received. Print also how much `/sys/class/net/eth0/statistics/{rx,tx}_errors` and `rx_dropped` grew.
   - `RESULT: ok` (exit 0) with no wrong byte, no lost connection and at least 6 MB/s in each single direction. "Both" must be right, but its speed is only reported.
7. **`make eth ARGS=cable`**, with Andre there. The script says on the screen what to do:
   - Three times: pull the cable out, wait for the Nano's "link down", put it back, wait for "link up", then a 2 s `both` run (retry the connection for 15 s: the Pi also needs time to bring its address back).
   - `STOP`: the Nano stops Ethernet, prints the free internal RAM, makes GPIO 35 an input with pull-up and checks that it reads high. Within 30 s Andre presses BOOT and it must see it low, then high again.
   - The Nano starts Ethernet again, and one more 2 s `both` run passes. The RAM after the stop must not have shrunk by more than 1 KB between a first and a second stop: do one stop and start by itself before this one.

## Tests

Hold `TEST.lock` while a command runs.

1. `make build T=eth`, `make flash T=eth`, `make eth`: `RESULT: ok`, twice. About a minute each.
2. The checker itself: an option of `pc.py` that changes one byte of what it sends; the Nano must count exactly one wrong byte, and the result be `failed`.
3. With the cable out from the start (Andre): a clear message after 10 s and `RESULT: failed`.
4. `make eth ARGS=cable`: `RESULT: ok`.

If the speed is under 6 MB/s, try in this order, and report what each gave: `CONFIG_ETH_DMA_RX_BUFFER_NUM=30` with `CONFIG_ETH_DMA_TX_BUFFER_NUM=20`; `CONFIG_ETH_IRAM_OPTIMIZATION` and `CONFIG_LWIP_IRAM_OPTIMIZATION`. If the generic driver seems to be the fault, stop: `espressif/ip101` is Andre's decision.

## When done

- `.claude/design.md`, "Network" and the "Ethernet" lines: the speeds, the RAM it takes and what BOOT does after a stop, marked "measured". `pinout.md`: which of the Ethernet pins is which.
- No `doc/` pages. Move 2.8a to `TASKS_DONE.md` and delete this plan, in the same commit.

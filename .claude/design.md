# Two of Hearts

## Goals (Andre, 2026-12-22)

- Everything Ace of Clubs has (`../ace-of-clubs/FEATURES.md`).
- 800x600 graphics with 256 colors, paletted.
- Bluetooth keyboard and mouse.
- A better OS: better design, and more compatible with POSIX through a POSIX layer.
- Transparency and PC interoperability: over USB, Claude can do everything a user can.
- **A self-hosted C compiler**, eventually: one that runs on the board, under this OS (a major goal).
- The same development workflow as Ace of Clubs.

## Hardware: Waveshare ESP32-P4-Nano

From Waveshare's documentation, the ESP32-P4 datasheet and the schematic (https://files.waveshare.com/wiki/ESP32-P4-NANO/ESP32-P4-NANO-schematic.pdf), read 2026-12-22. What was tried on our board is marked "measured" (`bringup/`).

- **CPU**: ESP32-P4, two RISC-V cores at 400 MHz plus a low-power core; 768 KB L2 memory, 32 MB PSRAM in the package, 16 MB flash. Not Xtensa: every Ace ELF must be rebuilt.
- **Radio**: none in the P4. An ESP32-C6-MINI-1 on SDIO (GPIO 14-19, reset GPIO 54) gives Wi-Fi 6 and Bluetooth **LE only**: classic Bluetooth keyboards and mice can't work.
  - **Link** (measured 2026-12-23, `bringup/c6`, `esp_hosted` 3.1.0): SDMMC slot 1, 4 lines, 40 MHz; connects in 1.9 s, reset of the C6 included, three times in a row. The C6 announces itself as an ESP32-C6, capabilities 0x0d: Wi-Fi, Bluetooth and LE only, all over SDIO. Its factory firmware didn't tell its version: it announced none and never answered the version request, which came in 1.0.0, so it was older than that.
  - **Firmware** (measured 2026-12-24, `bringup/c6-firmware` and `bringup/c6-update`): `esp_hosted` 3.1.0, our build, with Wi-Fi and Bluetooth LE; confirmed in three connections in a row, still 1.9 s each. The image has 1,430,816 bytes, 78% of the 1.75 MB area in Espressif's layout. The P4 sent it over SDIO in 10.7 s, and the C6 switched to it by itself. Both sides now join several frames in one SDIO transfer ("software aggregation", up to 15,872 bytes), the default of 3.1.0.
  - **Wi-Fi** (measured 2026-12-24, `bringup/wifi` and `make wifi`): on Andre's network, 2.4 GHz, channel 11, -37 dBm, WPA2, Wi-Fi 6, over TCP against the Raspberry Pi, which was on Wi-Fi too. 3.7-3.8 MB/s from the Nano and 3.1-3.8 to it; both at once, 2.4-2.9 and 1.8-2.3. No wrong byte and no lost connection. Ping 4-18 ms, once 63. An address takes 4 s, 2.8 of them to find the access point and join it; a wrong password is refused after 8.7 s with reason 15 (`4WAY_HANDSHAKE_TIMEOUT`). It takes 94 KB of internal RAM once started, the link to the C6 included (peak during transfers not measured). Settings: the buffers and TCP windows of Espressif's speed test (`sdkconfig.defaults`), no sleep between beacons (`WIFI_PS_NONE`), and `WIFI_STORAGE_RAM`, or the C6 saves the password in its flash. At its normal log level `esp_hosted` prints the network's name (tag `eh_wifi`). Its own tasks aren't tied to a core.
  - **Wi-Fi through the OS** (measured 2026-12-31, the driver `network`, 5.10.5, `make nano-speed`), against the computer archlinux, on a cable, -25 dBm; MB/s, averages of 7 runs, and of 5 of `make wifi` in the same hour:

    | | From | To | Both: from | Both: to |
    |---|---|---|---|---|
    | OS | 4.17 (2.96 to 5.50) | 4.84 (4.67 to 5.03) | 2.12 | 3.12 |
    | `make wifi` | 5.08 (4.30 to 5.53) | 4.45 (1.76 to 5.23) | 2.70 | 3.04 |

    - Ping 3.5 ms idle and 7.5 while sending. Internal RAM: 253 KB free once joined, 157 at the lowest, with both directions at once.
    - One of the 5 runs of `make wifi` received at 1.76 MB/s, for an unknown reason; the others at 5.1, and the OS always at 4.7 or more.
  - **Bluetooth keyboard** (measured 2026-12-27, `bringup/ble-keyboard`, NimBLE on the P4): the Rii RK302, which calls itself "Bluetooth Keyboard".
    - Pairing: 0.6 s, without a number. It was asked for one and can't type it, so the pairing has no protection against someone in the middle; it has no Secure Connections either. It takes a new address, one higher, each time it enters pairing mode, and stops answering at the old one: a search must drop devices that fell silent.
    - Keys: the usual layout, six at once, and the Caps Lock light works. The media keys are in a report of their own (ID 2, page 0x0C, one bit per key) and power, sleep and wake in another (ID 3, page 0x01); both are only read from its description, not pressed. It doesn't tell its battery's level.
    - Coming back, never pairing again: three times out of three after being switched off and on, and 4.8 s after a reset of the board, 3.5 of them to start the C6 and NimBLE (the keyboard was awake; whether it needed a key to come back wasn't noted).
    - Sleep: it leaves 10 min after the last key (595 s, seen twice; being asked for its name meanwhile doesn't keep it awake), and a key brings it back, encrypted 0.4 s after the connection. That key is lost (seen once); the next one arrives.
    - It takes 126 KB of internal RAM once connected, the link to the C6 included. No loss after three reconnections.
  - **All together** (measured 2026-12-27, `bringup/radio-together` and `make together`): the 960x540 video, the card at 40 MHz on the same SDMMC controller, Wi-Fi, and the RK302 connected. One run of 6 minutes: no wrong byte, no lost connection, no late video buffer. MB/s; "from" and "to" are the Nano's:

    | Card | Bluetooth | Wi-Fi from | Wi-Fi to | Card | Slowest video buffer |
    |---|---|---|---|---|---|
    | idle | keyboard | 0.38 | 0.60 | - | 91.3% |
    | writing | keyboard | - | 0.69 | 9.9 | 93.0% |
    | reading | keyboard | 0.67 | - | 11.6 | 80.1% |
    | reading | keyboard | 0.29 | 0.29 | 11.4 | 90.5% |
    | writing | keyboard | 0.51 | 0.38 | 9.6 | 89.7% |
    | idle | keyboard, searching | 0.51 | 0.53 | - | 88.5% |
    | reading | keyboard, searching | 0.57 | 0.36 | 10.6 | 93.1% |

    - **The keyboard slows the Wi-Fi most, not the card or the video.** In a short run without it (8 s per case), sending while the card is read gave 2.4 and receiving while it is written 0.8; the Wi-Fi alone gave 2.7 and 1.3 just after that run, and 3.7 and 1.5 after the long one. The keyboard was asked for its name ten times a second, so part of the loss may be the test's (OPEN_QUESTIONS).
    - A search without a keyboard connected slows it too: 0.4-0.8 each way (8 s). With one connected it changes little more.
    - The keyboard answers in 50-100 ms on average, 230 at worst.
    - Reading includes checking every byte, so its speed can't be compared with `bringup/sd-video`'s. That firmware's own buffers were at most 79% with the card in internal RAM: the radio takes some of the video's margin.
    - Internal RAM: 281 KB free with everything on, 169 at the lowest.
  - **The keyboard's signal** (measured 2026-12-27, `make flash T=ble-keyboard MODE=signal` in `bringup/`): the RK302 in pairing mode sends about 70 advertisements a second. Averages of one second: -53.5 to -55 dBm touching the computer, -67 to -74 about 1 m away. Single ones: -51 to -57 and -63 to -83. Held one way only, in one room.
  - **The Wi-Fi with the keyboard connected** (measured 2026-12-27, `make together-keyboard`): card idle, video on, no search, 10 s each way. MB/s, two rounds, and the average ping:

    | Case | Wi-Fi from | Wi-Fi to | Ping, ms |
    |---|---|---|---|
    | no keyboard (once, at the end) | 2.66 | 1.24 | 10 |
    | connected: every 15 ms, may skip 9 turns, its own choice | 0.97, 1.15 | 0.62, 0.74 | 35, 29 |
    | the same, asked for its name ten times a second | 0.97, 1.15 | 0.72, 0.64 | 35, 30 |
    | every 50 ms | 1.18, 1.13 | 0.80, 0.72 | 30, 53 |
    | every 15 ms, may skip 20 | 1.06, 1.02 | 0.64, 0.71 | 30, 29 |

    - **The connection itself costs it, whatever its interval.** The C6's fixed slices of the radio's time cause it (next item). A run just before gave 2.72 and 0.74 without the keyboard, 0.67-1.08 and 0.53-0.65 with it.
    - The keyboard asks for its own interval soon after connecting, and again when it is changed. NimBLE accepts by itself; the test refuses, and the keyboard stays.
  - **How the C6 shares its radio** (measured 2026-12-28, `make together-share`, with a trial firmware of the C6, `MODE=trial`): the keyboard connected and asked ten times a second, video on, 8 s each way, two rounds.

    | Sharing | Bluetooth's slice | Wi-Fi from, MB/s | Ping, ms | Keyboard's slowest answer, ms |
    |---|---|---|---|---|
    | the usual | 50% | 0.80, 1.11 | 25, 26 | 187, 201 |
    | `ESP_COEX_PREFER_WIFI` | 50%: it changes nothing | 0.89, 0.99 | 25, 27 | 185, 230 |
    | Bluetooth on standby (`ESP_COEX_BLE_ST_MESH_STANDBY`) | 20% | 1.66, 1.94 | 14, 14 | 213, 206 |
    | no slices (`coex_disable()`) | none | 2.39, 1.82 | 7, 7 | 170, 142 |
    | the usual, no keyboard | none | 2.70 | 7 | |

    - No connection fell and no byte was wrong in any of them. `coex_disable()` is internal to IDF (`private/esp_coexist_internal.h`), not a public setting.
    - Typing without slices during transfers (`make together-typing`, Andre, seeing the text): 452 keys in 10 lines; the 3 lines that differ hold only what look like typing mistakes, corrected with Backspace. No connection fell. Meanwhile 2.9 MB/s from the Nano and 2.35 to it. A first try, typed blind, missed one `x`, perhaps not pressed.
  - **The C6 without sharing** (2.12, measured 2026-12-28): its usual firmware is now built without Espressif's sharing (`CONFIG_ESP_COEX_SW_COEXIST_ENABLE=n`); the version is still 3.1.0. The old one was measured just before. MB/s, "from" and "to" are the Nano's; the keyboard connected, video on, card idle, 8 s each (`make together-keyboard ARGS=8`):

    | Firmware | From, average (range) | To, average | Ping, ms |
    |---|---|---|---|
    | with sharing | 1.28 (0.95-1.47) | 1.11 | 29 |
    | without | 3.41 (3.09-3.68) | 1.89 | 7 |

    - `make wifi`, no Bluetooth: 3.88 from and 2.18 to it (3.53 and 1.76 before); a download after 30 s of silence 2.42 (2.20 before).
    - **Bluetooth must not listen all the time.** NimBLE's defaults do, in a search and while waiting for a paired keyboard. Without sharing the Wi-Fi then hears no beacon, and its connection fell (reason 200) 2 times of 2. The part of the time that Bluetooth listens, video on:

      | Listening | Searching, both ways: from, to | Waiting for the keyboard: from; to |
      |---|---|---|
      | 30 ms of 90 | 0.28-0.44, 0.35-0.45 (no keyboard) | 1.68; 0.24 |
      | 30 ms of 300 | 1.30, 1.38 (keyboard connected) | 2.69; 1.17 |

    - With 30 ms of 300 the Wi-Fi never fell in them. A search heard 11 to 48 advertisements a minute; the keyboard connected in 12 s once and was back within 15 s of being switched on, but one connection took up to 59 s, perhaps because no key was pressed before.
    - The card read, a search and Wi-Fi both ways, 60 s each: 22 rounds good, 12 without the keyboard (1.8 from, 0.7 to) and 10 with it (1.5 and 0.4). One earlier run failed in this case: the card and the C6 stopped answering together (OPEN_QUESTIONS "Why does the card stop answering?").
    - Video: no late buffer with 30 ms of 300. With 30 of 90, two were late (102.9 and 102.1%), both while receiving and writing to the card.
    - NimBLE refuses to wait for a keyboard while a search runs (`BLE_HS_EBUSY`).
  - **Receiving takes the video's margin** (measured 2026-12-28, usual firmware of the C6, no keyboard connected, 12 s each, two rounds): the worst buffer of the video took 80% of its time while sending, 91.4 and 93.8% while receiving (1.4 MB/s), 86-89% with both. In the typing test, at 2.35 MB/s, 99.3%, with 19 buffers over our limit of 90% in 113 s. None was ever late.
  - **What was tried to keep that margin** (2.13, measured 2026-12-28, `make together-video`, no keyboard, card idle): 3 rounds of receiving for 20 s with each setting, and the base again after every two. "Over" counts the buffers over 90% of their time, of about 195,000.

    | Change | To the board, MB/s | Worst buffer, % | Over |
    |---|---|---|---|
    | none, first run | 1.66, 1.67, 2.03 | 94.9, 92.5, 90.4 | 6 |
    | threads with no core of their own on core 0 | 2.14, 1.81, 2.50 | 96.7, 95.0, 94.8 | 27 |
    | L2 cache of 256 KB, for 131 KB of internal RAM | 2.39, 2.73, 2.86 | 98.3, 95.9, 95.4 | 30 |
    | none, second run | 2.77, 2.89, 2.40 | 97.6, 95.2, 98.6 | 28 |
    | lwIP keeps 4 packets after a lost one, the old limit | 1.37, 1.32, 2.04 | 88.3, 88.4, 93.0 | 3 |
    | lwIP's code in internal RAM, for 32 KB | 3.19, 3.12, 1.95 | 94.3, 94.0, 95.8 | 14 |
    | none, third run | 2.43, 3.36, 3.75 | 95.1, 93.6, 96.7 | 31 |
    | TCP window of 32 KB, half | 2.90, 2.81, 2.86 | 92.2, 95.9, 94.2 | 15 |
    | lwIP in internal RAM and half the window, 5 minutes | 1.88, 2.06, 1.71, 1.41, 1.13 | 95.0, 100.6, 96.0, 94.6, 93.5 | 52, one of them late |

    - None passes. Only receiving under about 1.4 MB/s stayed within 90%, in two rounds; at 1.1 and 1.4 MB/s, in the long run, it didn't. With no data the worst buffer took 75-77%, sending at 3.2-3.4 MB/s 79-80%.
    - The base alone varies from 90 to 99%, so small gains can't be seen in these numbers.
    - The late buffer is the first one seen with a network: its 10 lines were ready 1.6 us after their time, in one frame of 18,076. No frame was lost, the picture didn't shift and no byte was wrong.
    - In all of them the worst buffers while receiving started at most 4 us late, so it is the lookup that gets slower. It is not the C6's threads on the video's core, nor an L2 cache that is too small. What is left, not proven, is the PSRAM itself, busy with the packets.
  - **Receiving, and lwIP's limit after a lost packet** (measured 2026-12-28, the Wi-Fi alone): by default lwIP keeps only 4 packets after a lost one and throws the rest away (`CONFIG_LWIP_TCP_OOSEQ_MAX_PBUFS=4`), so they are sent again. Without the limit (0), 3.2 MB/s on average instead of 2.2, six runs each, and a fourth to a fifth of the packets sent again. It is off in `bringup/wifi/sdkconfig.defaults`. Then `make wifi` gave 3.7 from the Nano and 3.1 to it. Sending slower from the PC didn't help.
  - **Stopping the link** (measured 2026-12-27, the driver `c6`, 5.8.2): `eh_host_deinit()` and a new connection work, 20 times of 20: 11 ms to stop, 1.86 s to be ready again, no memory lost. Also when the C6 fell silent after it was ready. The link alone takes 87 KB of internal RAM.
  - After a connection in which the C6 never spoke, `eh_host_deinit()` never returns, every time: the library's thread `sdio_write` waits for the C6's first message without looking whether it should end (`eh_host_bus_sdio.c:1138`, 3.1.0). Only a restart of the computer, or a change of the library, helps.
- **Display**: no video output, only MIPI-DSI, 2 lanes, on a 15-pin Raspberry Pi 4 style connector. The DSI bridge takes RGB888, RGB565, YUV422 or gray, no palette. The PPA has palette (CLUT) RAM in hardware, but IDF 6.1's driver doesn't support it (`ppa_blend.c:199`).
- **USB**: Type-C is a USB-UART bridge (CH343P, whose RTS and DTR reset the chip and enter download mode) on UART0 (GPIO 37/38, also on the header), used for flashing and the PC link; it can also power the board. A transistor (Q2) lets its 5 V into the board but nothing back out to the PC. Type-A is the high-speed OTG port. GPIO 24/25 are the chip's USB Serial/JTAG by default; we use them as plain pins.
  - **Type-C speed** (measured 2026-12-23, `bringup/serial`): 3 Mbit/s without an error, 300 KB/s to the PC and 300 to the board, 296 to the board with both at once; two runs of 20 s of each kind. The board's real speed is 3,004,694. Sender, receiver and interrupt were on core 0, with a 64 KB receive buffer and nothing else running: not tried with the video.
  - **IDF's UART driver with a send buffer spins** while the buffer is full, instead of sleeping (`uart_tx_all()`, 6.1.1): a task that sends without pause starves the ones below it, until the task watchdog prints into the data. Without a send buffer it sleeps, at the same speed.
  - **Flashing** at 3 Mbit/s works (four full writes): 253 KB in 1.9 s instead of 3.7 at IDF's 460800; the whole `make flash` takes 9.3 s instead of 11.3.
- **Audio**: ES8311 codec on I2S (GPIO 9-13), NS4150B speaker amplifier (enable GPIO 53), microphone. No headphone jack.
  - **Playing** (measured 2026-12-24, `bringup/sound`, `esp_codec_dev` 1.6.2, the Nano alone, off the perfboard): 16 bits, two channels, 6 buffers of 5 ms, no gap. Real rates against `esp_timer`: 48,000.0 from the APLL, 48,000.0 on average from 160 MHz, 48,076.9 from 160 MHz divided by 13. At volume 30 the board's microphone hears a 1 kHz tone about 30 dB or more above silence, and it disappears with the amplifier off.
  - **By ear** (Andre, 2026-12-24): clean at every volume from 30 to 100 (0 dB, full-scale tone, 1 s each) and from 100 Hz to 10 kHz; the three clocks sound the same, compared without knowing which was which; no clicks when the amplifier switches in silence, and no hiss with it on.
  - **With the video and the card** (measured 2026-12-24, `bringup/sound-video`, on the perfboard): no gap in 60 s with the 960x540 video and the card being read; 6 buffers of 5 ms are enough, and the writing task, on core 0 above the reading's priority, never waited more than 5.0 ms between writes. In silence the microphone hears no clear rise from the video or the card (-65 to -72 dB in all cases, the room's noise included). Andre: sound and video seem stable.
  - **Drive strength:** the OS must set the I2S outputs (GPIO 9, 10, 12, 13) to the weakest drive (0) before it talks to the codec. On the perfboard they disturb the I2C lines (GPIO 7, 8), above all MCLK: at IDF's default (2) about two of three readings of the codec failed, at 1 0.4%, at 0 none of 10,000. Off the perfboard the default worked (2.6.1).
- **Storage**: microSD, 4-bit SDIO (GPIO 39-44), powered from LDO 4 through a switch: GPIO 45 low, or not driven, is on; high is off. Measured 2026-12-23 (`bringup/sd`), with a 32 GB SDHC card, 16 MB files in blocks of 64 KB, all data right:

  | Clock | Buffer | Write MB/s | Read MB/s |
  |---|---|---|---|
  | 20 MHz | internal RAM | 7.1 | 9.0 |
  | 20 MHz | PSRAM | 7.0 | 8.9 |
  | 40 MHz | internal RAM | 11.7 | 16.6 |
  | 40 MHz | PSRAM | 8.6 | 16.3 |

  What the OS's driver must know:
  - **Drive strength:** IDF sets the card's lines to the maximum (3) at each mount, and then writes fail on our board at any clock, even 1 MHz (CRC errors, or the card stays busy). Reads still work. 0, 1 and 2 work at 20 and 40 MHz; we set 1 on GPIO 39-44 after each mount.
  - **Width:** `slot_config.width` must be 4. The default is 8 lines on slot 0, and the other four are GPIO 45-48: the power switch and VGA B1 and B0.
  - **Each new card needs the slot closed and opened again** (`sdmmc_host_deinit`, `sdmmc_host_init`, `sdmmc_host_init_slot`; 2.11, IDF 6.1.1): a card starts on one line, and `sdmmc_host_set_bus_width` can't go back from 4 to 1. Setting the clock of a new slot before its first command stops at an assert. The change to 4 lines puts D3 at the maximum strength again, so the strength is set after each start.
  - **LDO 4** is held by us at a fixed 3.3 V, with `pwr_ctrl_handle` NULL: IDF's helper wants the channel for itself.
  - **Before switching the card off**, GPIO 39-44 become inputs without pull-ups, or they would feed it through its data lines.
  - **Together with the 960x540 video** (measured 2026-12-23, `bringup/sd-video`, 40 MHz, blocks of 64 KB, 60 s each): reading 16.4 MB/s and writing 11.4 with the buffer in internal RAM, 16.3 and 8.2 in PSRAM, all data right and the video within its time, but only with the code running from PSRAM (DECISIONS "The code is stored in flash and runs from PSRAM"). Switching the card off and on doesn't disturb the video either.
- **Network**: 100 Mbit Ethernet (IP101).
  - **Alone** (measured 2026-12-27, `bringup/eth` and `make eth`, over a cable to the Raspberry Pi, TCP): 11.1-11.4 MB/s from the Nano and 7.9-8.3 to it; both at once, 10.4-10.6 and only 0.3-0.5 (OPEN_QUESTIONS). No wrong byte, no error counted by the Pi. Ping 0.15-0.2 ms. IDF's generic PHY driver is enough: the PHY answers at address 1 (registers 2 and 3: 0x0243, 0x0C54), and the link is up about 3 s after the start.
  - **Settings**: `bringup/eth/sdkconfig.defaults` (lwIP's windows and mailbox), IDF's own Ethernet buffers, everything on core 0. At full speed core 0 has no idle time for over 5 s, so IDF's watchdog of the idle task complains; it is off in the test.
  - **RAM**: 31 KB of internal RAM once started. A stop gives back 17 KB; the rest is what lwIP and the events take once. Starting again leaks nothing, but each closed connection holds a little for 2 minutes.
  - **The cable**: unplugged and plugged back three times, the data went on each time. Without a cable at the start, the driver just waits (registers 0 and 1: 0x3100, 0x7849).
  - **BOOT**: works again after Ethernet stops, but only once the MAC object is deleted (`mac->del()`), which `esp_eth_driver_uninstall()` doesn't do. Then Ethernet starts again.
  - **Together with the 960x540 video** (measured 2026-12-27, `bringup/eth-video`): 10.4 MB/s from the Nano, 6.8-7.7 to it, both at once 9.7-9.8 and 0.2-0.4. No late buffer, but little margin while receiving (`modules/kernel/video.md` "Bring-up").
- **Clock**: 32.768 kHz crystal (GPIO 0/1) and a header for a rechargeable RTC battery.
- **I2C**: GPIO 7 (SDA) and 8 (SCL), shared by the codec and the DSI and CSI connectors.
- **Free GPIOs**: the header has 28, but 10 already have a job: 0/1 (32 kHz crystal), 6 and 54 (C6), 7/8 (I2C), 37/38 (UART0), 45 (microSD power switch), 53 (amplifier). Left: 18, of which VGA takes 14 (`modules/kernel/video.md`). **Left after VGA, all free: 24, 25, 36 and 46.** GPIO 36 is a strapping pin with a pull-up, read only when BOOT is held at reset (it must be high for download mode).
- **GPIO 39-48 run on VDD_IO_5** (datasheet), which the board feeds from the chip's LDO channel 4, the same supply as the microSD card. The firmware must turn LDO 4 on at 3.3 V before video starts and leave it there, so the card never uses the 1.8 V UHS modes.
- **Clock and memory** (measured 2026-12-23, `bringup/board`): our chip is revision 3.2 and runs at 400 MHz. All 32 MB of PSRAM work at 200 MHz; revision 3 also allows 250, not tried. The L2 cache takes 128, 256 or 512 KB out of the 768 KB. With 128 KB (IDF's default), a small program has 585 KB of internal RAM free, the largest block 496 KB: enough for one 800x600 8-bit framebuffer (469 KB), not for a 960x540 one (506 KB).
- **Parallel RGB (LCD peripheral)**: signals go to any GPIO through the matrix; the bus is 8, 16 or 24 bits wide, but unused data lines, PCLK and DE can stay unconnected (-1). With `no_fb`, the `on_bounce_empty` callback fills each bounce buffer, which is where an 8-bit framebuffer can go through a palette (CPU cost not measured).
- **Buttons**: BOOT (GPIO 35, shared with Ethernet TXD1), RESET.

## Connections

The full pinout is in `pinout.md`; this is what lies outside video (`modules/kernel/video.md`). Nothing tried yet.

| Use | GPIO | Notes |
|---|---|---|
| PC link, console | 37 (TX), 38 (RX) | UART0 through the Type-C port's CH343P; no flow control lines; 3 Mbit/s each way (measured) |
| Free | 24, 25 | the chip starts with them as USB Serial/JTAG (25 has the USB pull-up): the firmware must turn that off before using them |
| Free | 36, 46 | 36 is a strapping pin (see "Free GPIOs"); 46 needs LDO 4 at 3.3 V |
| Spare | 6 | also goes to the C6's IO2 (R52): check that its firmware leaves it alone |
| I2C bus | 7 (SDA), 8 (SCL) | codec, monitor (through a level shifter), expansion devices |

- **Headphones** are left out for now (DECISIONS "Sound is the board's speaker only"). The ways back: a USB sound adapter on the hub, or a stereo DAC on the pins that are free again (24, 25, 36, 46).
- **Bluetooth audio.** Not through the C6: no classic Bluetooth (A2DP), and IDF 6.1 gives it neither LE isochronous channels nor LE Audio (`soc_caps.h`; only the H4 and S31 have them). Way out: a USB Bluetooth audio transmitter on the hub, the kind the computer sees as a USB sound card and that pairs by itself. Same driver as a USB sound adapter (USB audio class).
- **Monitor DDC.** Wiring in `pinout.md`. The monitor answers at 0x50. The lines are at 5 V and the P4 takes only 3.3 V: two channels of the board's level shifter go between (DECISIONS "Small hardware picks"). It shares GPIO 7/8 (DECISIONS). Consequences: 0x50 is the monitor's; EDID is read at 100 kHz; the I2C driver recovers a bus held low and reports it, since a bad monitor or cable would also cut off the codec. Without an answer (some cables lack these wires) the computer uses 800x600 at 60 Hz.
  - **Measured (2.10, `bringup/ddc`), on the Dell P2422H (2026-12-27) and the A1703-T (2026-12-24):** with the level shifter's own pull-ups, all readings of the EDID were good at 100, 50 and 20 kHz, 100 at each, three runs in a row.
  - **The codec was never disturbed:** 372 checks in about 3 minutes on the Dell, one each half second, with the monitor turned off and on, its power cord out and in, and the VGA cable out and in. The EDID also answers with the monitor off or without power (its memory lives from the 5 V of VGA pin 9), so an answer doesn't mean that the monitor is on. Only with the cable out is there none.
  - **The OS must free the bus at start**, with 9 clocks and a stop: a reset in the middle of a reading leaves the monitor holding SDA low, through any number of resets, and the codec is cut off too. In 62 resets at random moments SDA was held 40 times, and freed every time (A1703-T); the Dell does it too.
  - **A line shorted on the monitor's side silences the codec.** Seen 2026-12-24 with the shifter's SCL wire on VGA pin 10 (a ground) instead of 15: SCL stayed low with the cable in.
  - **Other addresses that monitors take:** 0x37, 0x4a and 0x4b on the Dell; 0x37, 0x49, 0x51-0x57 and 0x59 on the A1703-T. An expansion device with one of these clashes with that monitor, so no address for an external EEPROM (0x50-0x57) is safe with every monitor.
- **Slow devices behind a hub.** Espressif's USB host has no transaction translator, so full- and low-speed devices (keyboards, mice) fail behind a high-speed hub unless the host is installed with `fsls_only`, which makes the whole port full speed (12 Mbit/s). IDF 6.1.1 doesn't support that option yet, so our code sets two bits itself (`platform/nano/usb-port.c`; `OPEN_QUESTIONS.md`). Measured 2026-12-27 (`bringup/usb-host`, `espressif/usb` 1.7.0, `usb_host_hid` 1.3.0), with a Logitech keyboard (046d:c341, full speed), an HP mouse (03f0:094a, low speed) and Andre's hub, which is a high-speed one:
  - **Works:** the keyboard and the mouse, each alone in the port and both on the hub, with the Caps Lock light. In 10 s of typing and moving, 33 keyboard and 1,231 mouse reports, no transfer error, none lost. Three unpluggings of the mouse, the keyboard and the whole hub: all came back, and so did a start with everything plugged in. The library's error lines (`ESP_ERR_INVALID_STATE`, `Transfer failed`) at an unplugging are normal.
  - **The full-speed bit** (`HCFG.fslssupp`): without it the hub runs at high speed and the library refuses both devices. The library clears it twice each time the device in the board's own port (the hub, or a keyboard without one) leaves; unplugging behind the hub doesn't touch it. The check every 10 ms set it again in time, 10 times out of 10.
  - **The preamble bit** (`USB_UTMI.fc_06.pre_hphy_lsie`): a low-speed device behind a full-speed hub needs a preamble before each packet, and the chip's transceiver sends it only with this bit, which IDF never sets. Without it the mouse failed at its first request (`CHECK_SHORT_DEV_DESC`), 3 times out of 3; with it, it was found 8 out of 8. From [esp-usb issue 689](https://github.com/espressif/esp-usb/issues/689), where it was tried on chip revision 1.3; ours is 3.2.
  - **RAM:** 26 KB of internal RAM once started, 39 KB with the hub and both devices (the test's own queue and tasks included). The same amount was free before and after the unpluggings.
  - **For the driver:** a device may have several interfaces (this keyboard has three), and a report with no bytes can arrive when the hub leaves. The library doesn't tell clients about hubs, nor which hub a device is on, only its port. Stopping the library (5.7.2) works, 80 times out of 80, if its own thread switches the port off, and only while no device is being added (`modules/kernel/drivers.md`). A request that a device refuses gives `ESP_OK`: `hid_class_request_get_report` then gives a nonsense length (this mouse refuses it).
- **Ethernet and the BOOT button share GPIO 35** (TXD1). With Ethernet running, BOOT can't be a runtime button as it was for Ace's kshell.
- **Clock battery.** The board's connector charges its cell from 3.3 V through a Schottky diode (D2) with no resistor, so about 3 V: an ML2032 (rechargeable, 3 V) fits. Never a CR2032 (not rechargeable) or a LIR2032 (needs 4.2 V). But a cell probably can't keep the time on the unmodified Nano. Not proven: no cell and no real power-off was tried. Measured 2026-12-24, with the 3.3 V on (`bringup/clock`): holding the reset line low for 5 s restarts the RTC counter and erases the low-power registers, the same as a power-on (reset reason 1), with the switch to the battery on automatic or off, six times out of six in each. A software restart (reason 12) keeps both. So the RESET button, and the PC's reset over the serial port, lose the time too. The crystal runs at -39 to -41 ppm, about 3.5 s a day. Why (read 2026-12-23): low on the chip's reset line (EN, `CHIP_PU`) resets the whole chip, and the Nano ties EN to the main 3.3 V (R39, 10k), not to the battery, so EN falls with the power. Holding it up from the cell would drain about 0.3 mA through R39, days instead of years. The chip can switch to the battery by itself while awake (`PMU_HP_SLEEP_VDDBAT_MODE` = 2, in Espressif's "ESP32-P4 Battery Backup Solution"), but ESP-IDF 6.1.1 does it only for deep sleep. Espressif's hardware guide puts the reset threshold at 0.25 x VDD_BAT, so EN at 0 V should count as a reset on the cell too; its page shows the clock surviving only a power-off in deep sleep, and doesn't mention EN. Next: 2.9.2.

### Mounting

The connectors, the level shifter and the other parts are in `pinout.md` "Parts and modules".

**Nano upside down**: its LED ends up underneath; BOOT, RESET (side-mounted) and the microSD slot stay reachable (Andre). Seen from above the header rows are mirrored: wire by the printed pin numbers. Keep wires and copper away from the C6's antenna.

## Architecture

```
applications          (Ace's where they fit; new window manager)
higher libraries      ours, for games, sound files, ...; and the POSIX layer, only for ported software
base2h                our C library, thin: functions with types for each thing (9.1)
res2h                 the resource library: opens, moves and copies anything by its path; nearly the kernel's calls (9.1)
resources             everything is a resource; the resolver finds what a path is.
                      `pc-link`, beside `resolver`, makes the calls the PC asks for
drivers               one standard interface
FreeRTOS, ESP-IDF     on the Nano; the PC's own when emulated
```

## Open design questions

Discussed in this order: hardware, kernel, window manager, applications; Andre says when each is finished. Each answer becomes an entry in `DECISIONS.md`.

1. Video output: settled (`modules/kernel/video.md`).
2. Code base: settled (DECISIONS "New kernel, in layers").
3. The kernel: finished (Andre, 2026-12-22). Small details are marked "To define" below and in `modules/kernel/posix.md`.
4. The USB link to the PC: the Type-C port (DECISIONS). It exposes the whole tree ("PC link" below).
5. Input: BLE and USB, wired devices through an external hub (DECISIONS).
6. **Next stage**, not started. The window manager: how windows are arranged; how programs use the WM's fonts; the palette policy; text windows (the terminal folder is decided). Notes in "Window manager" below.
7. Dumb terminal: removed (DECISIONS "No dumb terminal and no text mode").
8. The rest of the hardware: built on perfboard (DECISIONS); powered by the Nano's Type-C port (DECISIONS "Power through the Type-C port only"); connectors and parts in `pinout.md`. The C6's firmware is updated by the P4 (DECISIONS). Open: a case or not.

### Chip features to support

List in DECISIONS "Chip features the kernel supports". What is known to need thought:

- **High-speed USB**: excludes keyboards and mice behind the hub (Espressif's host has no transaction translator). `fsls_only` is set when the host is installed, so the kernel has to choose a speed, or reinstall the host to change it.
- **Ethernet**: shares GPIO 35 with BOOT; IDF's generic driver works for its PHY (DECISIONS "Ethernet driver in the tests"; "Network" above).
- **PPA**: IDF 6.1's driver has no 8-bit palette format, but on revision 3 it can fill rectangles in 8-bit gray, which our indexes can pass for; scaling (bilinear) and blending would mix indexes. The 2D-DMA copies rectangles of 8-bit pixels. Both work during the video (2.2.5, `modules/kernel/video.md` "Bring-up"); the copy uses a private IDF header (`esp_private/async_memcpy_dma2d.h`).
- **JPEG**: works in RGB, YUV or gray, not palette indexes.

### Platforms

The portable kernel runs on the ESP32-P4 and, emulated, on the PC (DECISIONS); a PC that boots it directly must stay possible.

- **Threads, locks and time** come from the platform, through a small interface, `kernel/platform.h` (DECISIONS "The platform interface"; the calls are in `doc/internals/platform.md`).
  - Programs run on the Nano, one that crashes ends alone, and they can be stopped and paused (5.1.3; `doc/internals/nano.md` "Programs").

- **The kshell button**: the platform tells the kernel "the user asked for kshell"; on the Nano it is BOOT (DECISIONS "The kshell button is in the platform interface"). It calls `kshell_ask` (4.2.4; BOOT in 4.2.9).

- **Memory protection** is a compile-time option (DECISIONS). The kernel says which areas a program may use; the platform enforces it. On the P4 that means program (user) mode and the PMP. ESP-IDF 6.1 runs everything in machine mode and already uses part of the PMP's list ("Memory of a program" below), so ours replaces it. The trial (5.1.4.1) worked.
- **Calls to the kernel** go through one gate: a trap when protection is on, a direct call when it is off. The program says which call it wants by number (DECISIONS "Programs and the gate (6.2)").

### Emulator

The kernel running on the PC as a normal program (DECISIONS "The kernel also runs on the PC, emulated"). What it is for, in order (DECISIONS "What the emulator is for"): faster development, Claude debugging directly on it, perhaps a second development in parallel with the board's, and Andre trying how a feature feels.

- **What is common and what isn't** (DECISIONS "Only the drivers and the platform interface differ"). The same source code, compiled for each: the kernel's modules, the POSIX layer, the libraries and the applications. Written separately for the board and the emulator: the drivers and the platform interface, behind the same function signatures. The emulated hardware (screen, card, keyboard, ...) is part of the emulator, behind its drivers.

```
applications, POSIX layer, kernel modules     common source
---------- the same function signatures ----------
board's drivers and platform     emulator's drivers and platform
the Nano's hardware              emulated hardware, on Linux and SDL3
```

  What this asks of the interfaces, when they are written (section "Drivers"):
  - Storage needs two levels: sectors, a driver (the board's card and the image), and files, a kernel module above it with the common FAT code. The emulator's folder replaces both: it is a second file system, in `platform/pc/` because it calls Linux.
  - Network: the driver offers connections, not a network card, since the emulator uses the PC's own.
  - The platform interface also covers what depends on the processor: the last step of loading a program, and catching its faults.
- **Programs** are compiled a second time, for the PC, and the emulator's kernel loads that version (DECISIONS "The emulator runs programs compiled for the PC"). Each kernel refuses a program compiled for the other, with a clear message, such as "this program was compiled for the board".
- **The window** is an option of the one emulator, made with SDL3 (DECISIONS "One emulator, with an optional SDL3 window"). Without it everything runs the same, and the screen is still in `/dev/screen`.
- **Screenshots** must be easy for Claude to take, with or without the window, as image files it can show in the conversation (DECISIONS "Claude shows screenshots in the conversation"). Task 3.6.
- **A program that crashes** ends alone, as on the board with memory protection: the emulator logs its name and the source line, and tells its parent (DECISIONS "In the emulator, only the crashed program ends"). A fault in the kernel's own code is a kernel crash. Under `gdb` the emulator first stops at the fault. Not noticed: a program that writes into another's memory or the kernel's. A special build with the compiler's memory checks can find many of those; to test: that it works with programs loaded by our kernel.
- **Speed**: full speed, always so in tests. Once the window manager exists, an optional "board speed" mode slows the copies to the screen and the SD card to what was measured on the board (DECISIONS "The emulator's board speed mode"). The processor's speed isn't imitated, so what feels fast there must still be judged on the board.
- **The SD card** is either an image file of a whole FAT card, usually for tests, or an ordinary folder on the PC, usually for general use; chosen when the emulator starts (DECISIONS "The emulator's SD card: an image or a folder"). The image goes through the board's FAT code. The folder needs a file system of its own, which has to behave as `/sd` does: names ignore capitals, the same characters are refused, and links and executables exist. It has no raw card, and it is the default (`modules/kernel/fs.md` "The emulator's card as a PC folder (6.5)").
- **It runs on** any PC with Linux, ARM (Andre's Raspberry Pi 4) or Intel/AMD (DECISIONS "The emulator runs on Linux").
- **Several emulators can run at once**, each with its own card, settings and socket (DECISIONS "Several emulators at once; only the board needs a lock").

The smaller choices (DECISIONS "The emulator's defaults"):
1. `/rom`: the board's built-in files, with the programs compiled for the PC.
2. Settings kept in flash: a file on the PC.
3. Sound: the PC's speakers; without the window, played to nowhere at the right pace. It can also go to a WAV file (`modules/kernel/drivers.md` "The emulator's other devices (6.6)", also for 4 to 6).
4. Network: the PC's own connection; `/net/wifi` shows an invented network. Linux reserves the ports below 1024, so the emulator adds 8000 to them (80 becomes 8080) and says so in the log. The number is an option at start, so that two emulators can serve the same port.
5. Bluetooth: invented devices. The window's keyboard and mouse are apart from it.
6. Clock: the PC's plus a difference that is kept; setting it never changes the PC's.
7. Memory: the same total as on the board, so running out can be tested.
8. Screen: 960x540, with 800x600 and 848x480 as options; the window can be resized.
9. Terminal: where the emulator was started shows the log, as the cable does; the PC link uses the socket.
10. Kernel crash: the reason stays on the window until a restart; without the window, the emulator ends with an error, so tests notice.
11. Restart: starts again from zero; the window closes and opens again at the same place and size. Closing the window saves everything first; killing the emulator is a power cut.
12. Keys: Ctrl+Shift+F12 opens kshell (there is no BOOT button), Ctrl+Shift+F11 takes a screenshot.
13. The SD card's folder: links are Linux symbolic links, executables have Linux's executable permission.
14. Faults for tests: caused from outside, with nothing for it in the emulator (DECISIONS "No `/dev/emulator`: tests cause faults from outside").

To test early:
- Ending a program that is stuck in a loop, loading and memory checks: tried on 2026-12-25 in a scratch program on Andre's Pi, for 6.2 (nothing in the repository; planned in 6.2.1-6.2.3):
  - **Ending works**: a signal to the thread, whose handler returns to kernel code with `siglongjmp`. If the thread is inside a kernel call, the handler does nothing and the gate leaves at the end of the call. 8,000 programs ended while calling the kernel in a loop, six runs, no hang. The thread must count as "in the kernel" until its way out (`sigsetjmp`) is set, or it hangs. Programs can't use Linux's C library: one ended while holding its locks would block the emulator.
  - **Crashes work**: a bad write and a stack overflow end only that program; `addr2line` on the program's file gives the function and line.
  - **Loading** with `dlopen` from a file in memory (`memfd_create`), opened as `/proc/<process number>/fd/<n>`. With `self` in the path, `gdb` hangs. Keep the descriptor open while the program runs: if its number is reused, two copies of a program share their variables. Link with `-nostdlib -Wl,-Bsymbolic -Wl,-z,now`; `RTLD_NOW`. (Since 8.5.1, 2026-12-31, it is our own loader, `platform/shared/load.c`; the file in memory stays, for `addr2line` and the PC tool.)
  - **Memory checks**: GCC's `-fsanitize=address` doesn't start on the Pi (39-bit addresses). Instead, `-fsanitize=kernel-address --param asan-instrumentation-with-call-threshold=0 --param asan-stack=0 --param asan-globals=0` calls a function of ours before each access, which can check that the address belongs to the program. It found a write to the kernel's memory; a loop of only memory accesses ran about 15 times slower. It doesn't see errors inside the program's own memory.
  - Under ThreadSanitizer a stuck loop can't be ended (it delays signals), so that test stays out of `make test-threads`.
- `vfork` on the PC, as on the board ("Programs" below).

### Drivers

- A driver fills in the small interface of its device type (screen, disk, ...); common kernel code turns it into a resource (DECISIONS "Small drivers").
- Every driver, whatever its device type, also has a small common part: its name, start, stop, and its state (working, or failed and why; a driver with nothing connected is working, with no devices). The kernel starts them all from one list, which kshell can show, and any device can be restarted the same way (DECISIONS "A common part in every driver").
- Drivers know nothing of the tree: which path a device gets, such as `/dev/keyboard`, is decided in the kernel modules above (DECISIONS "Drivers don't know resource paths").
- Hardware that several drivers share has its own driver, which the others use; on the Nano `c6` (under Wi-Fi and Bluetooth) and `usb`. Such a driver has no device type, the kernel modules never see it, and it and the drivers above call each other by name, in both directions. To the kernel, each driver says which one it uses (DECISIONS "Drivers: device types, layers and restarts (5.2)").
- The device types (DECISIONS "The kinds of drivers"):

| Device type | What it offers | On the Nano |
|---|---|---|
| Screen | modes, framebuffer, palette, copy and fill rectangles | VGA |
| Keyboard | keys pressed and released, lights | USB, Bluetooth |
| Mouse | movement, buttons, wheel | USB, Bluetooth |
| Sound | samples out, volume | ES8311 |
| Disk | read and write sectors | microSD, later USB sticks |
| Network | connections, looking up names, interfaces and their addresses | Wi-Fi, Ethernet |
| Wi-Fi control | search, join, leave | C6 |
| Bluetooth control | search, pair, forget | C6 |
| RTC | read and set the time | the chip's clock or a DS3231 |
| NVRAM | small named values that survive power-off | internal flash |
| I2C bus | exchange bytes with an address | GPIO 7/8 |

- Data that arrives by itself (a key, a mouse's movement): the driver calls a function the kernel gave it at start, which puts the data in the kernel's queue and returns at once, so it can be called from an interrupt. If the queue is full the data is lost, and the kernel counts it and logs it. Network connections are the exception: the driver only says that something arrived, and the kernel fetches it when it has room (DECISIONS "Drivers hand over what arrives").
- A driver has zero, one or more devices. It announces each one to the kernel when it appears, with its name (such as "Rii RK302"), and again when it goes away; the kernel makes and removes the resource. What a device sends says which device it came from. Fixed devices, such as the screen, are announced once, at start (DECISIONS "Drivers announce their devices").
- No driver call waits forever: each ends with success or an error within a known time. The error says whether the request was bad or the device isn't answering. In the second case the kernel restarts the driver and, where repeating is harmless (sectors, but not sound), repeats the request. If it still doesn't answer, it does the same with the driver below, and everything that uses that one. If that fails too, the driver is marked as failed, the log says why, and the program gets an error (DECISIONS "The kernel restarts a device that stops answering").
  - To the modules a restart looks like unplugging and plugging in again: the devices go away, marked "because of a restart", and are announced again.
  - A restarted driver has lost its settings (speed, volume, palette, screen mode): the kernel module remembers them and sets them again. What can't be put back, such as network connections, ends with an error for the programs using it.
  - Open files survive only a restart made by the kernel, and only if the card is the same ("Disk" below).
  - Tested with fake drivers that stop answering (`test/kernel/drivers.c`).
- Copying a rectangle returns at once; the graphics driver cuts it into pieces, sends them at the pace the video can take, and says when it is done (DECISIONS "The screen driver paces the copies").
- Hardware shared by several drivers: the I2C bus does one exchange at a time; Wi-Fi and Bluetooth restart together on the Nano only when the fault is in the C6 below them.
- Each driver starts after the one it `uses`, such as the RTC after the I2C bus, whatever the order of the platform's list, and they stop backwards. One that fails at start doesn't stop the computer: the log says so and the rest goes on, even without a screen.
- After a kernel crash the normal calls can't be trusted. Two device types have a few extra crash calls, which use no interrupts, locks or memory allocation and start the hardware again from zero: disk (read and write sectors) and `graphics` (start the video in the text mode, for kshell). They answer "not available" if the board can't do it, and kshell goes on without them (DECISIONS "Crash calls in three kinds of drivers"). The cable has no driver: `console_read` and `console_write` always work (DECISIONS "The cable is only for kshell and the PC link (3.3)").
- What goes in a driver (DECISIONS "What a driver is"): a thin layer of code that isn't shared, behind the same interface on every platform, through which the kernel modules reach the hardware. The test for each one: the Nano, a Pico W, an ESP32-S3, an STM32 and a PC booted directly. Code goes above the drivers only if all of them can share it; if even one can't, it goes in the driver. The emulator counts less, because it works differently. Drivers of different platforms may still share source files (USB HID, a DS3231, connections over socket calls); the kernel never sees it.
- Built in, with all platform code in a folder per platform (DECISIONS):

```
kernel/              portable: resources, common device parts, processes, the drivers' interfaces (headers)
platform/esp32p4/    drivers and platform interface for the Nano
platform/pc/         the same for the emulated version
platform/shared/     files used by the drivers of more than one platform or connection
```

#### Graphics

The driver of the type `graphics` (DECISIONS "The driver is `graphics`, the module is `screen`") knows only a full-screen picture, or a grid of characters; windows, their fonts and the mouse pointer belong to the layers above (DECISIONS "The screen driver's calls").

| Call | What it does |
|---|---|
| List the modes | The sizes the hardware can produce, with how many colors (256 on the Nano), and for each whether the monitor accepts it, or that the monitor didn't say. Also what the mode has: a framebuffer that the CPU reaches, two pictures, a palette that can change, the game rectangle. On the Nano the driver asks the monitor (EDID) |
| Set the mode | Size, colors, and one picture or two (the desktop and full-screen games). Its memory never moves (14.9.1): returns, if the CPU can reach it, the address of the first pixel, the bytes per line and, with two pictures, where the second starts. One byte per pixel: (x, y) is at `address + y * bytes_per_line + x` |
| Show the other picture | With two: from the next frame on, so the picture never changes halfway |
| Set the palette | Optional. Some or all of the mode's colors (at most 256), at the next frame |
| Text mode | A grid of characters with colors, and a cursor; each driver shows it in its own way. At the resolution in use |
| Crash call | Starts the video again in the text mode, for kshell, after a kernel crash; "not available" if the board can't |
| Game rectangle | Optional. A game in a window: its 320x240 buffer, palette and position; the driver shows it at 2x where the desktop has the key color. Only one at a time |
| Copy a rectangle | From any memory to a picture; says when it is done. Can skip the pixels of one transparent color |
| Fill a rectangle | Optional. With one color; says when it is done |

- The driver chooses nothing: the kernel module picks the mode, also when the monitor didn't say what it accepts (DECISIONS "Choices and settings belong to the module").
- Why the calls are so: `modules/kernel/video.md` "Decisions". What a separate or weaker card will need: `video-card.md`.
- Without the optional calls, the module fills through `copy`, and a windowed game gets the nearest colors of the desktop's palette.
- The driver calls the kernel at every frame, so games and animations keep pace with the monitor.
- Colors are given as 24-bit RGB; the driver rounds them to what it has (12 bits on the Nano).
- The memory of the one or two pictures belongs to the driver, which gets it from the kernel's memory function, once, for the largest size (`modules/kernel/video.md` "One memory for each picture, for ever").
- Kshell uses the text mode, also after a crash (`modules/kernel/video.md` "Decisions").
- `/dev/screen/pixels0` and `pixels1` are the driver's pictures themselves; without a framebuffer they don't exist (`modules/kernel/video.md` "`/dev/screen/pixels` (14.9)" and "Two pictures, for the desktop and for games").
- Standard settings: `width`, `height`, `pictures`, `colors` and `modes` (the last two read-only). The palette is a block, `/dev/screen/palette` (`modules/kernel/video.md` "The palette is a block"): with 14.9 the driver gives its address, in the hardware's own format.
- With a full-screen game running, opening kshell changes to the text mode, and closing it changes back. Whether the picture underneath stays by itself depends on the driver; on the Nano it does.

#### Keyboard and mouse

The driver knows only which key moved, not what is printed on it (DECISIONS "Keyboard and mouse drivers send raw events").

| Device type | From the driver to the kernel | From the kernel to the driver |
|---|---|---|
| Keyboard | key number, pressed or released | turn the lights on or off (Caps Lock, Num Lock) |
| Mouse | movement (x, y), button pressed or released, wheel | nothing |

- Key numbers are the USB standard's (HID): the key next to Caps Lock is 4, whatever its label.
- Common code does the rest: characters (layout, Shift, Caps Lock, dead keys), repeats while a key is held, and releasing the held keys and buttons of a device that goes away.
- Standard settings, applied by the module `input` (`modules/kernel/input.md`): `layout`, `repeat_delay`, `repeat_rate` for the keyboard; `speed` for the mouse.

#### Sound

The driver plays one finished stream. The mixer, the synthesizer and the beep are in the kernel module above it (DECISIONS "The synthesizer and the beep are in the kernel module").

| Call | What it does |
|---|---|
| Describe | The rate, channels and piece size the device wants: 48,000 samples/s, one channel, 5 ms (240 samples) on the Nano |
| Start / stop playing | Switches the speaker's amplifier on and off |
| Play a piece | Hands over the next piece and returns at once. The driver tells the kernel each time it finishes one, and a kernel thread mixes the next |
| Set the volume | 0 to 100, done by the ES8311 on the Nano |

- Samples are always 16 bits. Programs that use another rate or format are converted by common code, with the mixing.
- If the kernel is late, the driver plays silence and counts the gap, which goes to the log.
- 30 ms are kept ready, as in the test of 2.6; less was not measured.
- Standard settings: `volume`, `mute`, `rate` and `channels` (read-only).
- If a button or knob changes the volume, the driver tells the kernel, so that `volume` shows the real value. Without volume in the hardware, the driver scales the samples itself.

#### Disk

Sectors only: numbered blocks of 512 bytes, with no idea of files. The FAT code sits above it (DECISIONS "The disk driver's calls").

| Call | What it does |
|---|---|
| Check | Asks the card now whether it is there; if that changed, the driver announces the card or says it went away. Made to the driver, since an empty slot has no device; a driver without it needs no regular check |
| Describe | Sector size, number of sectors, whether it is read-only, and the card's identity (maker, name, serial number) |
| Read sectors | From sector N, so many, into memory. Waits until it is done |
| Write sectors | The same, the other way |
| Flush | Returns only when everything written is really on the card |
| Crash calls | Read and write, without interrupts or locks |

- Common code queues the requests of several programs; the driver sees one at a time.
- Common code calls the check at start, about once a second while the card is idle, and after a read or write fails, to tell "there is no card" from "the card isn't answering"; only the second leads to a restart. The Nano's pin list shows no line that detects a card. USB sticks don't need the regular check, since USB tells when one is plugged in.
- After a restart made by the kernel, the identity is compared: with the same card, open files go on; with another, they give an error. If the card was really out, its open files are lost even if the same card comes back, since a PC may have changed it.
- A sector that the card can't read or write gives the program an error, without a restart; the rest of the card goes on working.
- Standard settings, all read-only: `size`, `name`, `serial_number`, `read_only`.
- **How long the check takes** (measured 2026-12-27, `bringup/card-check`, a 32 GB SDHC card, once alone and once with the 960x540 video, at 1000 ticks/s):

  | Slot | What is asked | Alone | With the video |
  |---|---|---|---|
  | Card already started | its status (CMD13) | 0.026 ms | 0.078 ms |
  | Empty, or a card not started | CMD0 and CMD8 | 1.2 ms | 1.2 ms |
  | Empty | IDF's whole start (`sdmmc_card_init`) | 27.7 ms | 27.7 ms |
  | Card | the whole start | 52.7 ms | 52.9 ms |

  - A card that is taken out is noticed by the first status asked after it, in under 0.1 ms. One that was just put in answered CMD0 and CMD8 at the first try, and then started at once, in 73 ms.
  - None of it disturbs the video, nor does the card going in or out: no late buffer, no lost frame, the slowest buffer at 76% of its time. That is the video's timing; nobody watched the monitor, where a dip of LDO 4, which also feeds VGA B1 and B0, could show as a blink of blue. To look at when 5.6 is tried by hand.
  - CMD0 resets the card, so CMD0 and CMD8 are only for a card that isn't started. Cards from before SD 2.0 (up to 2 GB) don't know CMD8 (OPEN_QUESTIONS).

#### Network

The driver includes TCP/IP, because platforms may use different software for it (DECISIONS "The network driver offers connections").

| Call | What it does |
|---|---|
| Look up a name | The addresses of a name, or (optional) the name of an address |
| Ping | Sends one and says how long the answer took |
| Connect (TCP) | Starts a connection to an address and port |
| Serve (TCP) | Takes a port; the driver announces each visitor |
| Open (UDP) | Sends and receives messages, each with its address |
| Send / receive | As much as fits or is there now; also says when the other side ended |
| End sending | "I have nothing more to send", but still receives |
| Close | Ends the connection |
| Connection options | `keepalive`, `no_delay` |
| Local address | This side's address and port |
| Interfaces | Wi-Fi and Ethernet: connected or not, addresses, automatic (DHCP) or fixed address |

- No call waits: each returns at once, and the driver says when a name was found, a connection opened, data arrived or there is room to send. Waiting and time limits are common code, so a program can give up at any moment.
- Wi-Fi and Ethernet are one network to the programs; with both connected, Ethernet is used.
- Encryption (HTTPS) is a library in the programs.
- The Nano's driver uses lwIP's callbacks, the emulator's uses Linux's sockets; they share the tests, not the source (`modules/kernel/drivers.md` "Network and Wi-Fi on the Nano (5.10)").

The module `net`, for programs: `/net` (`modules/kernel/net.md`). Design finished 2026-12-28 (Andre).

#### Wi-Fi control and Bluetooth control

They work alike: search, add, forget (DECISIONS "Wi-Fi and Bluetooth control").

| Wi-Fi call | What it does |
|---|---|
| Search | For some seconds, or until stopped. The driver announces each network: name, signal strength, whether it needs a password |
| Join | With a name and password; later says "connected" or why not (wrong password, not found) |
| Leave | Disconnects |
| Signal | The strength of the joined network's signal now |

| Bluetooth call | What it does |
|---|---|
| Search | For some seconds, or until stopped. The driver announces each peer (what isn't connected yet isn't called a device): name, address, keyboard or mouse, signal |
| Pair | With an address, and whether the number is required. The driver says which number to type on the new keyboard, then whether it worked. Can be given up |
| Set the paired peers | With their keys, so that they connect again by themselves. Those no longer in the list are disconnected, which is how one is forgotten |

- Common code remembers the paired devices, in the NVRAM; the known networks, with their passwords, are settings since 2026-12-28 (DECISIONS "`/settings/secrets` is encrypted on the card"). The keys of a pairing are bytes that only the driver understands, because NimBLE and other Bluetooth software keep them in different formats; name and address are readable.
- A program joins a network by adding it to `/net/wifi/known`, and follows its `state`; it is saved after it connects the first time (`modules/kernel/net.md` "A Wi-Fi network is saved only after joining it works").
- Common code chooses the network at start (the strongest known one) and tries again when the connection drops, soon at first, then less often.
- The drivers turn what keyboards and mice send (HID) into key numbers and movement. On the Nano, USB and Bluetooth share that source, which can be tested on the PC with recorded data.
- A paired keyboard that connects is announced as an ordinary keyboard.
- Standard settings: `on` for both (switches the radio off), `country` for Wi-Fi. `country` is set with the radio off: the module turns it off and on again around the change.

#### RTC, NVRAM and I2C bus

| Device type | Calls |
|---|---|
| RTC | Read the time and set it, in UTC. It also says if the time can't be trusted, as after a power cut without a battery |
| NVRAM | Get, set and remove a small value by name, up to 4 KB each. A power cut during a write leaves the old value or the new one, never a mix |
| I2C bus | Send bytes to an address, read from it, or both in one exchange |

- Time zone and the time from the network are common code; the time since the start comes from `kernel/platform.h`.
- The kernel writes to the NVRAM only when a value really changes, because writing to the Nano's flash may shift the picture (not tested with the code in PSRAM, `modules/kernel/video.md`).

### Programs

C, compiled to files and loaded when run (DECISIONS).

- **The compiler on the board** (major goal): it builds programs, later itself, never the kernel (DECISIONS). It is vcc (DECISIONS "The compiler on the board is vcc"), tried on the Nano on 2026-12-30: sizes, memory, times and what it refuses are in `reports/9.2.md`, and `reports/9.2-vcc.patch` corrects its 64-bit constants. To be made: `double` without the P4's help, our own assembler and linker (DECISIONS "The assembler and the linker on the board are our own"), and less memory for long functions.
- **Starting a program from another**: `posix_spawn`, and `vfork` with `exec` (DECISIONS). To test early.
  - `vfork` is only in the library: the parent itself runs the child's lines, `exec` calls `process_start`, and the library puts back what they changed and returns from `vfork` again (`modules/kernel/posix.md` "How `vfork` is tried (8.1)"). The kernel does nothing for it. Tried, and it works (8.1, 2026-12-30), on the Nano and on x86-64; not run yet on AArch64.
  - What it can't do: parent and child both running on after `fork` (some servers, a shell's background subshells). Those still need changes. Before `exec`, a child that waits for its parent hangs, as with any `vfork`: to be documented.
  - A full `fork` would need an MMU per process, which the P4 lacks, or swapping both copies in and out of the same memory (as the first Unix did with the disk). Kept as a later option.

### Our C library

The programs written for this system get a C library of our own: equivalent to POSIX's `unistd.h` and its companions, but simpler (Andre, 2026-12-28). A major task, 9.1, designed on 2026-12-31; the signatures are in `.claude/tasks/9.1.md`. Its folder, `library/`, begins with 10.1 (DECISIONS "The libraries for programs are in `library/`"). What other designs already leave to it:
- Reading `signals`: waiting for a certain child, choosing what "stop" does, keeping the messages meant for another thread (DECISIONS "`signals` is one for the program, and the C library reads it").

What was decided (2026-12-31):
- **The principle: a thin layer** over the files, the processes and the rest, not another version of them (Andre). What is more than that goes to a higher library, later ("The higher library", below).
- **The rule for each function** (Claude's proposal, Andre agreed): it does one thing of the kernel, with types in place of text, and hides at most the opening and closing around it. What joins several steps, or needs a thread, is of the higher library.
- **The levels** (Andre, 2026-12-31; the diagram in `doc/internals/README.md`). The lowest is a library of its own, the **resource library**, `res2h` (DECISIONS "The resource library is `res2h`"): open any resource by its path, as a stream, a block or a database, and read, write and close it (Claude proposed these functions, Andre made them a library apart). On it is this library, still low. On this one are the POSIX layer and our higher libraries, perhaps one for games. A program may use any level, so what a group doesn't cover, such as a rare setting or what another program created, never stops it. This library is `base2h` (DECISIONS "Our C library is `base2h`"); the resource library is `res2h`; the names of the files are Claude's, provisional.
- The kernel is all resources, and using one takes too much work in an application: open, read or write, close. For most things the library does it in one call.
- What a stream carries has a format that the kernel leaves free. The library closes it: numbers come as `int`, not as text, and a command is an enum with its parameters. Andre's example: in place of opening a resource, writing `stop 24` and closing it, one call with `stop` as an enum and 24 as an `int`.
- Where it makes sense to keep the resource open, the library opens it and gives a pointer, which the program uses and then closes, with the same types.
- The groups (Claude's proposal, Andre agreed; threads moved by Andre, since they are inside one program), each with its own header and its name at the start of its functions, after `b2h_`:
  - **The basics**: folders and links; settings; the program itself (arguments, input and output, being asked to stop); its threads.
  - **Other programs**: starting, stopping, pausing and waiting for them; communication (messages, shared memory).
  - **Devices**: keyboard and mouse; sound; screen (after its module, 14.9); network, with Wi-Fi; Bluetooth; the small ones (clock, power, random, log).
- What exists once (`/dev/random`, the keyboards joined in one) takes no "which one"; what can be several (cards, network interfaces, paired devices, chips, programs) takes which one as the first parameter (Andre raised it; the rule is Claude's proposal, Andre agreed). If something single gets a second one, the old function stays for the main one, and a new one takes which.
- **Resources: `res2h`, in place of the group of files** (Andre, 2026-12-31). Its interface is agreed; the signatures are in `.claude/tasks/9.1.md`. A program deals with resources, and a file is only one kind, so what was agreed for files is in the library below, for any resource. What works the same on any path is in `res2h`; what knows what the thing is, in `base2h`.
  - Opening and closing, as a stream, a block or a database, and getting what the parent handed over; reading, writing and the rest of each type. These are the kernel's calls as C functions, which today are in `test/programs/resources.c`.
  - By path, one call each: move (and rename), copy, remove, whether it exists, its type and size (Claude's proposal but for move and copy, Andre agreed).
  - Any open resource: wait, save now, lock and unlock, information (Claude's proposal, Andre agreed).
  - Creating a stream, a block or a database, one call each (Claude's proposal, Andre agreed). A file is created by opening it.
  - **Links are a higher concept too**, not a fourth type (Claude's pick, Andre agreed). Why: the kernel follows them while it finds a path, so nobody ever has one open; a link is a second name for a resource. Removing and moving act on the name, so on the link itself; copying, whether it exists and its information go through it, so one that leads nowhere doesn't exist.
  - A resource has a full path, and is a stream, a block or a database (Andre). Folders exist, but are a higher concept, mostly of the file system; to `res2h` one is only a database. So its information has only those three types, and no date or marks (Claude's reading of it; a file counts as a block, as in the kernel).
  - Line by line is of the higher library (Andre, Claude's pick), since the kernel gives only pieces of bytes, and a line needs several steps and memory for what is left over.
- **Folders and links** (2026-12-31, Claude's proposal, Andre agreed), in `base2h`: create a folder, and list it, each item a struct with name, type (an enum: file, folder, link), size, date and marks; the same struct for one path; create a link, and say where it leads.
- **Settings** (2026-12-31, Claude's proposal, Andre agreed): one call to read a setting, with its default, and one to save it at once, for each type (`int`, text, yes or no, decimal); one to go back to the default, which removes what the user chose.
  - **The program says the name of its settings in each call**: `"editor"` is `/settings/editor`. Why: found by itself, it would be the name of the program's file, so renaming the file would lose the settings, and the kernel cuts it to 31 bytes. It also reaches the settings of another program. The cost: one more parameter, always the same. Rejected: finding it by itself (Claude's first pick); saying it once at the start, a hidden state.
  - **Reading always takes a default, so it never fails** (Andre): without the card, the setting or a valid file, the default comes. Why: a program works without checking anything. The cost: it isn't told; who needs to know opens the settings as a database. The default comes also for a value of another type and a text that doesn't fit, with a line in the log (Claude's pick).
  - Several at once: one call opens them as a `Database`, which `res2h` changes, and closing saves all together (a save takes about 0.1 s on the Nano).
  - Those of the computer (volume, keyboard layout) are in the groups of the devices.
- **The program's variables and current folder** (the needs were decided in "Init", below, and DECISIONS "The current folder belongs to the shell"; the functions are Claude's proposal, Andre agreed): read and change a variable of `env`; read and change the current folder; make a short path full, since `res2h` and the kernel take only full ones. The programs that it starts get both.
- **Terminal** (what each does is agreed in "Terminal", below; the names are Claude's proposal, Andre agreed): `b2h_pty_create` creates a pty in the program's own `shared`, and `b2h_pty_own` gives the one where the program runs.
- **Starting programs** (2026-12-31, Claude's proposal, Andre agreed): three functions, by the rule above. Create a pipe; start a program with its parameters, and say where its input comes from and where its output goes (without that, they are the caller's); wait for it to end, which gives its result. The shell (11.10) joins them. The cost: who uses a pipe must remember to close its own ends, or the next program waits forever. Replaces, the same day, one call that did it all.
- **Being asked to stop** (2026-12-31, Claude's proposal, Andre agreed): both sides are on `signals`, and no program sees its text.
  - All about signals should be somewhat like Unix (Andre). A program has three ways (Claude's proposal, Andre agreed):
    - It does nothing, and "stop" ends it (DECISIONS "`signals` is one for the program, and the C library reads it").
    - It gives the library a function, which runs as soon as the signal comes, wherever the program is (`process_on_signal`), as a signal handler of Unix. As there, the function should only set a mark, which the program looks at when it can save and end: the data may be half changed at that moment.
    - It reads its signals when it wants, each as an enum.
  - **"stop" while a program waits for a child ends it**, unless it reads its signals or gave a function (Claude's pick, Andre agreed). Why: waiting opens the program's `signals`, and from then on the kernel no longer ends it by itself, so a simple program would ignore Ctrl+C. The trial of `vfork` settled the same for `waitpid` (`modules/kernel/posix.md`).
  - To ask another program to stop, one function takes its number and writes the "stop". The shell does it for Ctrl+C.
  - **"stop" suggests, and ending by force comes after** (Andre, 2026-12-31). A program that doesn't read its signals ends at once with "stop"; one that reads them answers it; if it doesn't end, its parent can end it by force. Closing what it had open is always the kernel's work. The kernel already does all this (`doc/internals/process.md` "Signals"). So the library also has a function to end a program by force. Rejected: the library holding the "stop" back until a safe point (Claude's pick).
- **Sound, the notes** (2026-12-31, Claude's proposal, Andre agreed): the program opens the sound and gets a pointer, chooses an instrument by an enum (piano, flute, ...), then calls "play a note", with the note and its strength, and "let it go". It never sees the MIDI bytes.
- **Sound, samples that a program makes** (2026-12-31, Claude's proposal, Andre agreed): it opens the sound with its format (samples a second, channels, bits) and gets a pointer, writes samples in pieces, and closes. The library makes the WAV header that the kernel expects (`doc/internals/audio.md`), which the program never sees.
- **Sound, the volume** (2026-12-31, Claude's proposal, Andre agreed): one call each, with nothing open: read the volume, change it, turn mute on or off. It is the whole computer's; a program that wants only its own sound lower makes its samples lower.
- **Sound, a recording** (Andre, 2026-12-31): not a call that plays a whole WAV file, which is too high a level for this library. It must be low enough for a programmer to do low-level things. Another library, later, gives the higher level. Replaces, the same day, one call that plays a file and returns at once.
- **Keyboard and mouse** (2026-12-31, Claude's proposal, Andre agreed): the program opens it, and each read gives one event as a struct. Of the keyboard: the key, whether it was pressed, repeated or released, what is held (such as Shift or Ctrl), and the character, if there is one. Of the mouse: movement, buttons and wheel. The keyboard's layout is read and changed with one call each, as the volume (Claude's proposal, Andre agreed).
- **The small ones** (2026-12-31, Claude's proposal, Andre agreed): one call each, with nothing open: read and set the clock, restart the computer or turn it off (Andre), get random numbers, write a line in the log. And the time since the start, `uptime` in `/dev/clock`, which never jumps, for a game to measure its frames (Claude's pick, Andre agreed).
- **Threads and locks**, one group (2026-12-31, Claude's proposal, Andre agreed): start a thread, giving a function and a value for it; wait for one to end; create a lock, take it, give it back. A lock is a resource, so the same one serves two programs that use its path. Whatever we do here, POSIX's threads must be possible on top of it (Andre): 8.7 tried it: they are, and this group needs nothing more for them. Beside it they use streams, to wait and wake, and `thread_start` with the size of the stack.
- **What `res2h` has isn't repeated in `base2h`** (2026-12-31, Claude's reading of the two libraries, Andre agreed), **except to complete a pair** (Claude's proposal, Andre agreed): sending a message is only a write, but who finds receiving looks for it beside. So creating, opening and closing a stream of messages, creating shared memory, and taking a lock and giving it back are of `res2h`. `base2h` keeps a lock without a path, for the threads of one program; sending a message, and receiving one with its sender as a number; opening shared memory and getting its pointer in one call; and the program's name. Ending a program by force stays too, since it takes the program's number.
- **Communication** (2026-12-31, Claude's proposal, Andre agreed; where each part is: the point above): the options of what is created are parameters, in place of keys of text, so a mistake shows when compiling.
  - Create a stream for messages; then open it, send and receive, and who receives knows who sent.
  - Create shared memory; who opens it gets a pointer to it.
  - Give the program a name, by which others find it.
  - What is in the messages is the programs' own, so the library only carries the bytes.
  - No messages with a priority (`mq_send` in POSIX): all come in order (Claude's pick, Andre agreed). Few programs use them, as far as Claude knows. A task comes only if a program to be ported needs them.
- **Network** (2026-12-31, Claude's proposal, Andre agreed, if all that POSIX's sockets do is possible on it, since many programs to be ported use them): connect to an address and a port; wait for visitors on a port, each of which comes as a connection; send and receive; ask the address of a name. Wi-Fi: list the networks in range, join one, forget one.
- **Bluetooth** (2026-12-31, Claude's proposal, Andre agreed): what the kernel has (`doc/internals/bluetooth.md`), only for keyboards and mice. Built (9.1.13): `doc/developer/b2h-bluetooth.md`.
  - Search for what is near; pair one, following its progress, with the number to type on it; list the paired ones, and whether each is connected; forget one; turn the radio on and off.
  - Left to who opens the resource: `pair_without_number`, rarely used, and `first_keyboard`, which is more for the system's screen. Keys and movements come by the group of keyboard and mouse.
- **POSIX on top of communication and network** (Andre asked for the check; made by Claude on paper the same day, from `modules/kernel/posix.md` and `doc/internals/net.md`; nothing was run). The kernel has what is needed for nearly all of it, but the library must also give:
  - a time limit in all that waits, none and zero too;
  - the kernel's handle of all that it opens, for `poll` (`res_wait`) and to hand it to a new program;
  - connecting without waiting, and what a connection's `settings` have: both addresses, the options, and ending only the sending;
  - UDP: send to an address, receive with the sender;
  - all the addresses of a name, not only the first;
  - whether a stream is made as a pipe, in `/shared` or in the program's own `shared`.
- **What only POSIX needs isn't in `base2h`: the POSIX layer does it directly** (Andre, 2026-12-31), on the resources by their paths (`/net`, `/proc`, `/dev`), with `res2h`, or with the kernel's calls where there is no path. Why: our library stays small, and the kernel already has it all. It replaces what the point above asks of the library for POSIX alone; what is on the page already stays. From a check of the signatures on paper (Claude; nothing was run), this is the layer's own:
  - By path: sockets (`/net/tcp/connections` and `/net/udp/connections`, with `from`, `settings` and the `data` stream, which a child inherits and `core`'s descriptors hold), the name of an address, dates and marks of files, `id` and `device`, a terminal's settings, priority, times.
  - By the kernel's calls: `process_start` with an `env` and any resources, `process_replace`, `thread_start` with a stack size, `thread_number`, `res_info` for `fstat` (`Res2hInfo` has less), `memory_more`.
  - The exception is what comes in `signals`, which has one reader in each program (DECISIONS "`signals` is one for the program, and the C library reads it"), and one of our programs may use a ported library (Claude's proposal, Andre agreed). So `base2h` waits for any child too, and in a function of its own also hears that one was paused or continued; it sends any text as a signal, and gives one that it doesn't know with its text and sender.
- **The whole library is made at once** (Andre, 2026-12-31), all groups, since everything else will depend on it. Each group gets a test program that calls all its functions, for Andre to try on the bench: one that plays each function of the sound, for example. Rejected: each group when an application needs it (Claude's pick). The screen's group still waits for its module (14.9).
  - One task for each group, one right after the other (Claude's proposal, Andre agreed): the resource library first, then folders and links, then starting and stopping programs, then the rest. So the first shell (11.10) can begin before the sound and the network are ready. They are 9.1.1 to 9.1.13, planned on 2026-12-31 (`modules/kernel/base2h.md`).

Open:
- The group of the screen, after its module (14.9): 9.6.
- **The higher library** (Andre: this one is low-level, in files too, and another gives the higher level). So far it has: a whole file read or written in one call, the writing safe against a power cut (into a temporary file, which takes the old one's place at the end; both must fit on the card meanwhile), reading a file line by line, and playing a sound file without waiting. Claude's proposal, not agreed yet: copying and moving in the background, with progress and cancelling, since `res2h_copy` waits. Its task is 10.9, still to design. Perhaps with the libraries of section 10, such as `audiofile` (10.7).
- **A settings editor** (Andre, 2026-12-31) sees and changes the settings of any program with what there is: it lists `/settings`, and opens one by its name. It can't see a setting that was never saved, since the defaults are in the program's code. Claude's idea, for later and not agreed: a list of the settings (name, type, default, description) inside the program's file, which the editor reads.
- For planning the higher library, the safe writing: a file that takes another's place is a new one, so its marks are lost, and who has the old one open goes on with it. The kernel's `replace` (`doc/internals/folder.md` "Files that are open") has neither problem, but no call gives it to programs.

The POSIX layer is built on it, and `printf`, `malloc` and `strlen` come from musl (8.2; DECISIONS "The POSIX layer is built on our own library").

### Init

The first program that runs when the computer starts (11.9). Ours, written with "Our C library", above.
- In the long run it starts the window manager, which opens everything else. Until there is one, it opens the shell (Andre, 2026-12-31).
- Which program it opens is a setting of init's, so that one can change between the window manager and the shell. The setting has the program's path (Andre, 2026-12-31), with arguments, since a terminal is between init and the shell ("Terminal", below; Claude's proposal, Andre agreed). Without it, init opens `/rom/bin/terminal /rom/bin/shell`; below, "the shell" is both together.
- When the shell ends, by `exit` or a crash, init opens a new one at once. If it falls several times in a row, right after opening, init stops trying and shows the error on the screen (2026-12-31, Claude's proposal, Andre agreed). Why: the computer would open and close shells without end.
- If the path in the setting doesn't exist, or its program falls several times in a row, init shows the error and opens the shell in `/rom/bin`. Only if that one falls so too does it stop trying (2026-12-31, Claude's proposal, Andre agreed). Why: one can always get in and correct the setting.
- **`PATH`** gets its first value from init ("Shell", below), and the other programs inherit it in their `env`. Each can change its own, such as the shell, for itself and for what it starts from then on, as in Unix (Andre, 2026-12-31). The kernel passes no `env` by itself (`doc/internals/process.md`, `env` NULL is none), so the function of our C library that starts a program gives the caller's, unless told otherwise; and the library needs functions to read and change it.
- After it stops trying, it waits for a key, and then tries all again, without restarting the computer (2026-12-31, Claude's proposal, Andre agreed). Kshell is still there with the board's button.
- It is in the ROM, in `/rom/bin` (Andre), and only there (2026-12-31, Claude's proposal, Andre agreed). Why: the computer starts up to the shell also without a card, or with a bad one. The cost: changing init means writing the system to the board again. Rejected: looking on the card first, where a bad file could stop the computer from starting.

Planned on 2026-12-31 as 11.9.1 and 11.9.2. What the planning settled, such as the setting, the number of falls, and that the kernel opens kshell if init itself ends: `modules/apps/init.md`.

### Shell

**Since 2027-01-02 the system's shell will be `sh`, and ours is put away** (DECISIONS "`sh` becomes the system's shell"; 11.12, 11.13). Until 11.13.2 what is below is what runs, and afterwards only "The one to keep" and `PATH` hold.

Ours, written with "Our C library", above (DECISIONS "The first shell is our own"). In two steps (Andre, 2026-12-31):
- **The first version** (11.10): much like DOS. It basically only runs commands, at first perhaps without scripts, not even as simple as `.BAT` files. It is mostly for testing. It has pipes and redirection (Andre). Editing the line with the arrows, and the earlier commands, are inside it, not in our C library (Andre). Why: this shell is temporary. Rejected: a function of the library that reads a line, for any program (Claude's pick).
- **The basic commands** for resources, much like Unix's: `ls`, `cp`, `mv` and the like (Andre). In the first version they are all inside the shell (Andre). Rejected: each a program of its own, which the shell to keep could use too (Claude's pick). For planning: pipes and redirection must work with them too, as in `ls > list.txt`.
  - The list to begin with (2026-12-31, Claude's proposal, Andre agreed): list, copy, move; enter a folder, create one, remove; show a file on the screen, write a text; list the running programs, end one; `exit`. And one of our own, to read and change a value in a database, such as the volume.
  - An editor too, also inside the shell (Andre, the same day), simple like that of kshell. Why: the whole shell will be thrown away later. Rejected: a program of its own in `/rom/bin` (Claude's pick).
- **Where a command is looked for**: in the folders of `PATH`, as in Unix (Andre, 2026-12-31). By default `/rom/bin`, with the system's programs, and then `/sd/bin`, with those that the user installs or compiles (Claude's proposal, Andre agreed), the same order as the libraries. So a program on the card doesn't take the place of one in the ROM, unless its whole path is typed or `PATH` is changed.
- **The prompt** shows where the user is, the current resource, and ends with a symbol other than `$`, so that it is clearly not a Linux shell (Andre). It is a red heart and then `>`: `♥>` (Andre, 2026-12-31). The font Fortuna has the heart. Rejected: `>` alone, as in DOS; the heart alone.
- Planned on 2026-12-31 as 11.10.1 to 11.10.5. What a line can have, the names of the commands and the smaller choices: `modules/apps/shell.md`.
- **The one to keep** (11.11): open. Andre finds the Unix shell old and its syntax odd, and will study what could take its place.

Ideas for the second, none decided (from what Claude knows, not looked up):
- Tcl: the first word is the command, the rest its parameters; Jim is a small version in C, made to be embedded. Old too, and calculations are awkward.
- Nushell: commands return tables, not text, which fits a system whose folders are databases. In Rust, too large to port.
- Xonsh: a line is either a command or Python.
- Claude's proposal: simple commands, Lua (11.4) when a line needs logic, and commands that return data. The hard part is a clear rule for which of the two a line is.

### Terminal

What shows a text program's output and gives it the keys (7.30). In discussion since 2026-12-31. Settled before: DECISIONS "A terminal is a standard folder", "The terminal uses libvterm", "The terminal window selects and pastes"; what it does above the text mode, `modules/kernel/video.md` "The calls of the text mode (14.4)".
- **Two parts** (Andre, 2026-12-31). The core understands the codes and keeps the text, and doesn't know where the keys come from nor where it is shown. It isn't in the kernel. Around it is what connects it:
  - Full screen, in the text mode: a thin layer in the kernel, for the keys and the video.
  - In a window: the window manager does all of it.
  - Rejected: the whole terminal as a module of the kernel (Claude's pick).
- **In the text mode the core runs in a program**, a terminal that has the core as a library (2026-12-31, Claude's proposal, Andre agreed). Init opens the terminal, and the terminal opens the shell. The kernel's layer gives it the video: characters with colors, the cursor, scrolling, and the size, the calls that the driver already has (14.4). The keys it reads from `/dev/keyboard/events`, which exists. Why: a mistake in the core ends only the terminal, not the system. Rejected: the core inside the kernel's layer.
- **The kernel's layer is `/dev/screen/text`**, the first part of the module `screen` (14.17); the pixels, the palette and the windows come later (14.9, 14.10) (2026-12-31, Claude's proposal, Andre agreed). Why: the shell doesn't wait for the rest, and the text is apart from the pixels in `/dev/screen`.
  - It is a block, a grid as `/dev/screen/pixels`: each position has a character, its color and that of the background, and a program changes through a pointer only those that it wants. The size and the cursor are settings beside it (2026-12-31, Claude's proposal, Andre agreed). Rejected: commands as text, such as "write this at row 5", easier to try by hand, but each change has to be made up and read. How the driver learns what changed, and the rest that was left for planning: `modules/kernel/video.md` "`/dev/screen/text` (14.17)".
- **The resources** (Andre, 2026-12-31):
  - `/dev/screen/pixels0`, and `pixels1` when there are two pictures: blocks with the pixels of the screen, to read and to write; a flush shows that one. `frames` says when a new frame starts, and `screenshot` is a copy of what shows (14.9.3). In the text mode, what is written shows nothing until the picture is back.
  - `/dev/screen/text`: a block with the characters and their colors (the grid, above). Shows only in the text mode, as `pixels` only in the graphics mode; what is written meanwhile is kept (14.17). The terminal in full screen writes here (Claude's proposal, Andre agreed). Why: scrolling rewrites about 20 KB, not the whole picture, which through `copy` takes about 130 ms on the Nano (`modules/kernel/video.md`). Rejected: drawing the letters in `pixels`, one code for full screen and window.
  - `/dev/screen/palette`: a block with the 256 colors, in the format of the hardware: on the Nano 2 bytes each, `0x0RGB` (14.9).
  - `/dev/screen/settings`: the size, to read and to write, the possible sizes, and the keys of the text (`modules/kernel/video.md` "`/dev/screen`, the smaller choices").
- **A pty is a folder in the terminal's own `shared`**, `/proc/7/shared/pty1` (2026-12-31, Claude's proposal, Andre agreed): the one of DECISIONS "A terminal is a standard folder". Andre saw that ptys have nothing to do with `/dev/screen`, where they were at first. Since later the same day it is a type of its own in the kernel, which does the line discipline (`modules/kernel/ipc.md` "The line discipline is in the pty, in the kernel (7.33)"). It has:
  - `input`: a stream with what is typed, which the shell reads.
  - `output`: a stream with what the shell writes, text with codes, which the terminal reads.
  - `settings`: a database with `columns`, `rows`, `echo` and `lines` (whole lines or single keys), and those of `doc/internals/pty.md` "settings".
  - Why two streams: they are the kernel's ordinary ones, and a test can type into one and read the other. Rejected: one stream, as in Linux, which needs a new kind with two ends, and a rule about who has which. The grid of characters isn't here: that is between the terminal and what shows it.
  - It ends with the terminal, even by a crash, and who reads or writes its streams gets `ERROR_GONE`. An editor subscribes to `settings` to hear of a new size.
  - Rejected: `/shared/pty1`, a shorter path and all in one place, but it would stay after a crash of the terminal, with a shell that waits for ever.
- **The terminal is a program** that talks to its pty, to the screen, to the keyboard and to the mouse. In the GUI, each terminal that opens creates a new pty too, but it draws, and gets keys and mouse, through the window manager (Andre, 2026-12-31). It has libvterm inside, which turns the codes into cells, and keys and mouse into codes.
- **A program finds its terminal by a variable in `env`**, `TERMINAL=/proc/7/shared/pty1` (2026-12-31, Claude's proposal, Andre agreed). The terminal gives it to the shell, and the rest inherit it, as `PATH`. A call of our C library reads it, and the POSIX layer can make `/dev/tty` from it. Rejected: the kernel remembering each program's pty, as Linux does: it can't be lost or wrong, but it is one more thing in the kernel.
- **Creating a pty** (Andre, 2026-12-31): at the low level, by creating it with the type `"pty"` (at first, each of its files); our C library has a function that does it. Rejected: a special path, `new_pty`, whose opening creates one (Claude's pick).
- **The terminal opens what its argument says, and ends when that ends, with the same result** (2026-12-31, Claude's proposal, Andre agreed). So it isn't tied to the first shell, a window can open `terminal edit notes.txt`, and init's rules for a shell that ends or falls hold as they are. The cost: the text on the screen goes with it, so the terminal writes the reason of a crash, and init waits 2 s before it opens another (`modules/apps/init.md`).
- **Ctrl-C** (2026-12-31, Claude's proposal, Andre agreed): the shell writes in the pty's `settings` the numbers of the programs in front, such as `foreground = [14, 15]` for `ls | more`, and the pty (at first, the terminal) sends "stop" to the `signals` of each. With the list empty, Ctrl-C goes to the shell as a key, which clears the line. An editor that wants the key says so in `settings`, with `ctrl_c_as_key`. It is Linux's foreground group. Rejected: the terminal telling the shell, which stops its programs; each shell would have to listen while it waits.
- **libvterm from the start** (2026-12-31, Claude's proposal, Andre agreed). Why: nothing is thrown away, and it doesn't delay the shell, since our C library waits for the standard one (8.2) too. Rejected: a small interpreter of ours first, with about 15 codes.
- **Smaller choices** (2026-12-31, Claude's proposal, Andre agreed):
  1. The terminal keeps the last 1,000 lines that left the screen, about 540 KB of PSRAM at 135 columns (by calculation). Shift+PageUp, Shift+PageDown and the mouse wheel go through them.
  2. The pty (at first, the terminal) does the echo and the editing of a line (Backspace, Ctrl-U, Ctrl-D for the end) for programs that read whole lines. The shell reads keys, since it edits its own line.
  3. `TERM=xterm-256color` in `env`. In the text mode the 256 colors become the nearest of the 16.
  4. The mouse in full screen: a pointer of one inverted character. Programs that ask for the mouse get its codes. Selecting and pasting come later, with the windows.
  5. No Ctrl-Z for now.
  6. When kshell closes, the module `screen` shows the text again from its own copy of the grid, and the terminal notices nothing.
  7. 7.30 is only the terminal in full screen. The one in a window comes with the window manager, from the same core.

- **The core is in `library/terminal/`, built into the program** (2026-12-31, Claude's pick, Andre agreed), not a shared library. Why: only one program uses it until the window manager, and its interface can still change freely. The cost: later each of the two programs has its own copy. It opens nothing: bytes and keys go in, cells and bytes come out, so it is tested alone on the PC. Its interface: `doc/developer/terminal.md` (built, 7.30.1). Rejected: `terminal.1` in `/rom/lib`; a core that opens the pty itself.
- **The smaller choices, from planning (7.30)** (2026-12-31, Claude's proposal, Andre agreed):
  - libvterm is the copy of the graphics card (MIT), tested there with tmux and Neovim, with one character per cell in place of six: accents that come as a character of their own are lost, and it takes less than half the memory.
  - Light gray on black; bold shows as the bright color.
  - It draws at most 60 times per second. Why: long outputs aren't slowed by the screen.
  - New text doesn't move the view of who looks back in the history; a key that types returns to the end.
  - If the program can't start, the terminal ends with that error, and init shows it.
  - `TextCell` goes to `kernel/program-types.h`, the header that programs share with the kernel.
  - Tasks: the pty (7.33), the core (7.30.1), the program (7.30.2), history and mouse (7.30.3). The shell waits only for 7.30.2.

### POSIX layer

Only for ported programs and libraries; what is written for this system never uses it (DECISIONS "The POSIX layer is only for ported software"). Our own programs use "Our C library", above.

All POSIX functions were checked against this design: `modules/kernel/posix.md`. It led to 14 additions to the kernel, all decided (DECISIONS), each with small details still to define.

A library outside the kernel (DECISIONS), built on "Our C library", above. What it keeps for itself, since the kernel won't: file descriptor numbers and `errno`, both in its part `core` (8.2). What it needs from the kernel, both decided:

- **What a new program receives**: only what its parent hands over (DECISIONS). The library hands over all the descriptors POSIX says are inherited.
- **Stopping another program**: "stop" sent to its `signals` stream asks it to finish; removing its folder ends it. Ctrl-C sends "stop", which ends the program directly if it never opened its `signals` (DECISIONS "Every program has `signals` from the start"). The library builds POSIX signals on this (`modules/kernel/posix.md`, addition 3).

### Threads

A program can have several. They communicate through the IPC resources, streams first. Every resource has a mutex, and generic ones can be created (DECISIONS).
When a lock was released because its holder died, the next one is told, by `last_holder_died` of `res_lock` (`modules/kernel/resolver.md`): the data may be half changed.

### Crashes

A kernel crash stops the computer and shows the reason on the screen and in the log until a reset (DECISIONS). With memory protection, a program that crashes ends alone, and its parent and the log are told (DECISIONS).

### Kshell

A small shell beside the kernel, built on the driver interfaces; started by BOOT, through the PC link, or by a crash; shown on the display and the Type-C cable at once; the programs pause while it is open (DECISIONS). Design finished 2026-12-26 (Andre). BOOT can't open it while an Ethernet cable is in (GPIO 35); the PC link can.

What it is for (Andre, 2026-12-26):
1. To look into the kernel and the hardware.
2. To find out when something is going wrong, and why.

What he would like it to do (Andre, 2026-12-26):
1. List the kernel's drivers and modules.
2. Show their current state.
3. Change that state.
4. Move around the resource paths, and edit, delete, copy and move resources.
5. A crude editor for what is at a path.
6. A command to read and write streams.
7. A crude editor for databases.
8. Do what the functions of the drivers and modules offer, through higher-level commands.
9. Show memory, the heaps, the tasks and the processes, as Ace's kshell did.
10. Look into one process, such as at its memory.

The list of drivers and modules shows for each its state, how many errors and restarts it had since start, and the last error with its time, such as `sd: working, 40 errors, 40 restarts, last: no answer, 3 min ago` (DECISIONS "Drivers and modules count their errors"). Built by 4.1.1.

The details of a driver or module come from the table of its values (DECISIONS "Each driver and module has a table of its values"): `show sound` prints them, `set sound.volume 40` changes one. A row can be a list, such as the open files or connections: kshell follows it item by item.

The same table lists the actions of the driver or module (DECISIONS "Drivers and modules offer named actions to kshell"): `do sd restart`, `do audio tone 440 500`. After a crash only the actions marked as safe in the table work, since they run the module's code; none are at first.

`check` prints only what looks wrong, and runs by itself when kshell opens. A row of a table can say what is normal for its value, such as "free memory: at least 1 MB" (DECISIONS "Kshell points at what looks wrong: `check`").

`ps` lists the processes, and `ps 12` shows one in detail (DECISIONS "Kshell shows what a process is doing, not only its numbers"), with lines such as `thread 2: waiting 40 s for the lock of /shared/list, held by process 15`. It also shows the address in the code where each thread is.

Each command on a resource takes a path, and opens and closes it by itself: `cat /sd/notes.txt`, `write /proc/12/signals stop` (DECISIONS "Kshell's commands on resources open and close by themselves").

A crude full-screen text editor, `edit`, serves files and databases; a database appears as TOML or JSON, by its name (DECISIONS "The name of a file says if it is TOML or JSON"), and a save with an error in it is refused, says the line, and stays in the editor. `set /settings/system audio/volume 40` changes one key of a database (DECISIONS "Kshell has one text editor, and `set` for a single value"). `unset /settings/system audio/volume` deletes one key.

The programs are paused, but `run 2000` lets them go for 2000 milliseconds, and `run` until a key is pressed (DECISIONS "Kshell can let the programs run for a while"). A program that draws straight to the screen, such as a full-screen game, stays paused, and kshell says so.

The commands (DECISIONS "Kshell's list of commands and small choices", "Kshell uses the Unix names where Unix has the same thing"):

| Command | What it does | After a crash |
|---|---|:-:|
| `check` | shows only what looks wrong; also runs when kshell opens | yes |
| `log` | shows the kernel's log | yes |
| `show` | lists the drivers and modules, with state, errors and restarts | yes |
| `show sound` | shows the values of one | yes |
| `set sound.volume 40` | changes one of its values | only plain values |
| `do audio tone 440 500` | runs one of its actions | only those marked safe |
| `ps` | lists the processes | yes |
| `ps 12` | shows one: memory, threads, what it waits for, what it has open | yes |
| `kill 12` | ends a process, the same as `rm /proc/12` | no |
| `run 2000`, `run` | lets the programs go for 2000 ms, or until a key is pressed | no |
| `tasks` | lists the system's tasks: processor time, stack | yes |
| `heap` | shows memory: total, free, largest free piece | yes |
| `ram ADDRESS` | shows what is in memory | yes |
| `wram ADDRESS BYTES` | changes what is in memory | yes |
| `ls`, `cd` | lists a folder, moves to another | no |
| `cp`, `mv`, `rm`, `mkdir` | copies, moves, removes, makes a folder | no |
| `cat PATH` | prints a file, or what is waiting in a stream | no |
| `hexdump PATH` | shows the bytes of a file, stream or block, in hexadecimal and as letters | no |
| `write PATH TEXT` | writes to a file or stream | no |
| `edit PATH` | opens the text editor, for files and databases | no |
| `set PATH KEY VALUE` | changes one key of a database | no |
| `unset PATH KEY` | deletes one key of a database | no |
| `format sd` | asks, ends the OS, then erases a card and prepares it as FAT32 or exFAT | yes |
| `repair sd` | asks, ends the OS, then checks a card and frees lost space | yes |
| `wifi`, `wifi scan`, `wifi join NAME`, `wifi forget NAME` | shows, finds, joins and forgets Wi-Fi networks | no |
| `ping NAME` | asks another computer for an answer | no |
| `pair`, `pair list`, `pair forget NAME` | pairs a Bluetooth keyboard or mouse, lists and forgets them | no |
| `date` | shows or sets the date and time | no |
| `restart` | restarts the computer | yes |
| `off` | closes everything, so that the power can be turned off | no |
| `help` | lists the commands, or explains one | yes |
| `exit` | leaves kshell, and the programs go on | no |

Small choices:
- `set sound.volume 40` changes only the running value, until a restart. To keep a change: `set /dev/audio/settings volume 40`, which `audio` saves.
- Kshell checks each address of a list and stops at a limit, so that a list damaged by a crash can't trap it. `ram` and `wram` check every address too.
- `check`: "recent" errors are from the last 10 minutes, and waiting "too long" for a lock is over 5 seconds.
- `cat` on a stream prints what is already in it and returns at once (DECISIONS "Kshell doesn't show a stream live"). It takes the messages, so the program won't get them.
- `cat` refuses what isn't text, unless forced (DECISIONS "`read` is for text, `hexdump` for bytes"). `cat -f PATH` forces it. `hexdump PATH START` begins at a position, for big things such as the card.
- `write` adds to the end of a file, and creates it if it doesn't exist.
- `cp` and `mv` ask before replacing something; `rm` refuses a folder that isn't empty; `unset` of a key that doesn't exist or is read-only says so and changes nothing.
- A command that can't work after a crash says so.
- Typing: history with the arrows; Tab completes commands, paths, modules and values.
- Output larger than the screen, from any command, opens in a mode like `less`, to move up and down in it (DECISIONS "Long output of any kshell command opens in the `less` mode"). There, `/` followed by some text searches for it (Andre, 2026-12-26).

How it reaches things (DECISIONS "How kshell reaches things"):

| | Kernel alive | Kernel crashed |
|---|---|---|
| Display | through the video driver, borrowed from its module | its crash call, which starts the video again in the text mode |
| Cable | `console_write` and `console_read`, of the platform interface | the same |
| Keyboard | through its driver, borrowed from its module | not available; keys come from the PC, by the cable |
| Resources | the kernel's calls, with a time limit | not available |
| Kernel internals | reads its structures | the same, checking each pointer |
| SD card | through the kernel | not available (DECISIONS "After a crash, kshell doesn't read the card") |

- If a call runs out of time (the kernel is stuck but didn't crash), kshell offers to switch to the crashed way.
- **Display**: kshell gives characters to the driver's text mode, and closing it goes back to the mode that was there (`modules/kernel/video.md` "Decisions"). The crash message and the start of the system show the same way.

### Log

`/dev/log`, in memory (such as the last 64 KB; `modules/kernel/system.md`), saved to the SD card on a crash without the kernel's normal code (DECISIONS). Claude's proposal for the saving: at start the kernel makes sure `/sd/crash.log` exists, with its full size in one piece, and remembers where it is on the card; on a crash, a small separate routine writes straight there. It touches no FAT tables, so it can't damage the other files. Without a card, the reason is only on the screen and the cable. To test: that the card can be started again from a crashed kernel.

### The kernel modules

The modules above the drivers (DECISIONS "The list of kernel modules"). They are designed one by one, in the order of the group 7 of `.claude/tasks.yaml` (`screen` is in the group 14, with its driver). No driver has the name of a module (DECISIONS "Names of drivers and modules"):

| Module | Responsibility |
|---|---|
| `resolver` | Where programs reach everything, by a path, as a stream, a block or a database. Gives each module its path, finds what is at a path, follows links, lists `/` and `/dev`, and calls the module that has the thing. Also the common work: databases to and from TOML and JSON, changes not flushed yet, waiting, turns between threads |
| `process` | `/proc`: starting and ending programs, threads, memory, `signals`, pause, registered names. Also what each program has open: positions, locks, waiting for several at once, closing everything when it ends |
| `ipc` | The streams, blocks, databases and mutexes that programs create, in `/shared` and `/proc` |
| `settings` | `/settings`: the defaults from `/rom/settings` plus the changes in `/sd/settings` ("Settings" below) |
| `copy` | Copies and moves of files and folders between places of different modules or cards, with their progress (`/proc/<number>/jobs`) |
| `fs` | Files on the card, and mounting; `/dev/sd`: the raw card and its details, only to read |
| `ramdisk` | Files in `/tmp` |
| `rom` | Read-only files in `/rom` |
| `input` | `/dev/keyboard`, `/dev/mouse`: joins all keyboards and mice, turns raw events into text |
| `screen` | `/dev/screen`: choosing the video mode, the framebuffer, the palette. On top of it and of `input`, the windows: each one (frame) is an offscreen buffer; combines them in their z-order and draws them, manages damage, and who gets the input events |
| `audio` | `/dev/audio`: mixer, synthesizer, beep |
| `net` | `/net`: connections, names, Wi-Fi |
| `bluetooth` | `/dev/bluetooth`: searching and pairing |
| `introspection` | Kernel calls, for debugging only, that give the values and actions of every driver and module to one debugging program in the GUI and to the PC link (7.18) |
| `i2c` | `/dev/i2c`: exchanges with the chips on the bus, for programs. Its driver is `i2c_bus` |
| `system` | The small ones: `/dev/clock`, `power`, `random`, `null`, `log` |
| `pc-link` | The board's side of the PC link: carries out the calls that the PC asks for, and runs tests ("PC link" below; the group 3 of `.claude/tasks.yaml`). Over the Type-C cable, or a socket in the emulator |

Not in the list: the kernel utilities, reusable code for drivers and modules (DECISIONS "Kernel utilities"), the drivers' common part, the platform interface, the log and crash code (below the modules); kshell (beside them).

Open:
- `screen`: whether it also chooses who gets the input, or only delivers it to the window the WM chose; who draws the mouse pointer; how programs reach the keyboard and screen when no WM is running (games always run inside it: DECISIONS "Games run inside the window manager"); whether kshell's `run` still leaves a full-screen game paused ("Kshell").

### The module `introspection`

Kernel calls with which one program in the GUI, and the PC over its link, look into the drivers and modules, for debugging and testing (DECISIONS "The PC can make the calls a program can make"; DECISIONS "The module `introspection`: kernel calls for debugging, not `/kernel`"; task 7.18). It is a thin layer over the functions of the parts (DECISIONS "Parts: one table for kshell and for programs (4.1)"), which kshell calls directly. Agreed on 2026-12-26; the names are for its plan.

- **The functions**: list the parts, with state and counts; list a part's values; read one item of a list, all its rows at once; change a value; list a part's actions; run one.
- **Values are text** in both directions ("40", "yes", "3 min ago"). Each comes with its type, its limits, its help and whether it looks wrong, so that the program can draw a slider or a checkbox.
- **Running an action** waits until it ends, and returns an error and an optional line of text.
- **Changes aren't announced**: the program asks again when it wants, for example once a second.
- **A list can change between two reads**: each item is whole, but one may be missed or appear twice.
- **Version**: the program says which version of the structs it was compiled with, and the kernel refuses another one with a clear error.
- **Requests and answers are flat structs**, the same bytes for a program and over the cable; the small choices too: `modules/kernel/introspection.md`.
- **Its own header**, included on purpose. The header and the documentation say that it is for introspection and debugging, not for regular use; nothing enforces it.
- **Only the tables of the parts**: processes are in `/proc` and the log in `/dev/log`.

### The module `process`

Tasks 7.8.1.1 to 7.8.5.5. Design finished 2026-12-28 (Andre); the calls and the later decisions: `modules/kernel/process.md`. Its folders: "Communication between programs (IPC)" below.

- **Starting a program**: `process_start(&description, &number)` (DECISIONS "A program is started by a call of its own"). The description has the program's path, `args`, `folder`, `env`, and what it inherits: resources that the parent has open, each with a label: the standard `input`, `output` and `error`, and any others. The program asks for each by its label (`modules/kernel/process.md` "Inherited resources are a label and something open"). Pipes are streams that the shell creates in its own folder (DECISIONS).
- **When its parent ends**, a program goes on, with `parent` 0, unless it was started with `ends_with_parent` (DECISIONS "Programs go on when their parent ends, unless started with `ends_with_parent`").
- **`signals`** is there from the start; until the program opens it, "stop" ends the program directly (DECISIONS "Every program has `signals` from the start").
- **Signals are for the whole program**, never for one thread (DECISIONS "Only the whole program gets signals, not one thread").
- **Who reads `signals`**: the basic C library, which gives the program functions to wait for a child and to choose what "stop" does (DECISIONS "`signals` is one for the program, and the C library reads it").
- **Ending a program**: "stop" in its `signals` asks, and removing its folder ends it at once. The kernel follows a "stop" with force, after 2 seconds, only for `ends_with_parent` (DECISIONS ""stop" is only a request").
- **A thread** ends when its function returns or with its program, never by force alone (DECISIONS "One thread can't be ended by force").
- **Threads**: `thread_start` gives the thread's function a pointer (`modules/kernel/process.md` "A thread gets a pointer, not a list of resources"). The end of the main function ends the program.
- **`pc-link`** has a number and a folder, with `signals`, so the PC is a parent like any other; kshell isn't a process (DECISIONS "`pc-link` has a folder in `/proc`, kshell doesn't").
- **Memory**: `memory_more` gives the next piece; at most 8 areas with memory protection.
- **Interrupting the main thread**: built (7.8.5.4), with the call `process_on_signal`. How it works is in `doc/internals/platform.md` "code_interrupt", `emulator.md` "Programs" and `nano.md` "Interrupting a program"; why, in `modules/kernel/process.md` "A function that runs on signals". From the trial 7.8.5.3 (2026-12-29), what those don't say:
  - **`longjmp` out of the function** leaves nothing behind on either platform (1,000 times).
  - **ThreadSanitizer** takes the interruption and calls inside it, but not `longjmp`, which hung; a crash inside the function closed the emulator in 2 of 3 runs. So its tests have the mark `not-threads`.
  - **Time on the PC**, from asking until a call made by the function arrives: 0.1 to 0.5 ms on average and up to 28 ms, with other builds running.
- **The small choices**: `ended`'s forms, `process_replace`, `process_register`, the keys of `info` and `settings`, limits (DECISIONS "The small choices of `process`").

Open:
- Loading code while running (plugins, a compiler): with the compiler (section 9).

### The resource path resolver

Programs reach everything through it (DECISIONS "`resolver` and `view` are one module"). Tasks 7.4, 7.23, 7.24 and 7.5; the design, with all the calls: `modules/kernel/resolver.md`. Finished 2026-12-28 (Andre). In short:

- **A module registers** a text, its type, and its function `open`. The resolver chooses the path: `/dev/audio`, or `/dev/audio2` for a second one; a few known types have their own place, such as `/proc`. A new device needs no change in the resolver (DECISIONS).
- **Each thing at a path is a resource**, a struct with its type and the functions of the module for it. The way of an open: the program calls `process`, which asks the resolver; the resolver calls the module's `open`, and after that the functions of the resource.
- **Files**: each card is an instance of fs. `/dev/sd` is the card, and `/sd` its files, mounted from it (DECISIONS "`/dev/sd` is the card, `/sd` its files"). A file gives only the calls of a block; the resolver makes the stream and the database from them.
- **What is open, locks and waiting** for each program belong to `process` (DECISIONS "`process` keeps what each program has open").
- **Links**: opening a path follows them, also in the middle of it; the entries of a folder show the link itself, with `to`, so removing, renaming and `ls -l` never follow one (DECISIONS "Opening follows links, a folder's entries show them"). Any module can answer "this is a link to that path", as `process` for `/proc/player/1`.
- **The small choices**: DECISIONS "The resolver's small choices": relative links, loops, `..`, length, capitals.
- **Removing what is open**: the name goes at once, the contents with the last user (DECISIONS "Removing something that is open").
- **Moves between two modules** belong to `copy`, with `file_move`, by path (`modules/kernel/copy.md`).

What programs create to communicate, in `/shared` and in the folder `shared` of each program and thread, belongs to the module `ipc` (`modules/kernel/ipc.md`; DECISIONS "The module `ipc` owns what programs create to communicate"; "Communication between programs (IPC)" below).

### File systems

A kernel module, not a device type (DECISIONS "File systems are a module"). Design finished 2026-12-26 (Andre).

- **What it has**: files on a storage device. Those in `/tmp` are in another module, `ramdisk` (DECISIONS "`ramdisk` is beside fs, not below it").
- **Taking the card out**: at any moment it is idle, with no eject (DECISIONS "The card can be pulled out without ejecting it").
- **Power cuts**: a mark on the card and a message, no check at start; a command to repair it (DECISIONS "After a power cut the kernel says the card may need a repair, and doesn't check it").
- **FAT**: FatFs (DECISIONS "The FAT code is FatFs, our own copy").
- **Formats**: FAT and exFAT (DECISIONS "Cards in FAT and in exFAT"), in the card's first partition that has one of them (DECISIONS "Only the first partition of a card that we can read").
- **Mounting**: by itself, when a card is put in and at startup (DECISIONS "Cards are mounted and unmounted by themselves"). By hand only in kshell. Programs can't mount or unmount; they see what is mounted in `/` (DECISIONS "No `/mounts`: `format` and `repair` are commands of kshell").
- **Formatting and repairing**: the commands `format` and `repair` of kshell (DECISIONS "No `/mounts`: `format` and `repair` are commands of kshell"). After a confirmation they end the OS (DECISIONS "`format` and `repair` end the operating system").
- **What it can do** (DECISIONS "What fs can do"), and `ramdisk`, the FAT code and the PC folder too:
  - Files: open, close, read or write at a position, write at the end, change the size, save to the card now.
  - Names: create a file, folder or link; remove; rename or move within the card; list a folder; see the details (type, size, date, executable, read-only, where a link points); change the date and the executable and read-only marks.
  - The card: name, format, size, free space, read-only. fs also says when a card appears or goes away.
- **Its header is stable** (DECISIONS "The header of fs is a stable interface"): the callbacks of the resolver, for files, and `fs.h`, for mounting (`modules/kernel/fs.md`).
- **What fs does above the FAT code and the PC folder**, once for both: saving after a second, exact dates, refused characters, removing an open file, two programs with one file, trying again after a driver restart.
- **Capitals** are ignored by each. On Linux the PC folder has to search for the name; if it holds both `A.txt` and `a.txt`, a list shows only one, the other is reached only by its exact name, and the log says so.
- **The small choices**: DECISIONS "The file systems' small choices".

### Settings

The module `settings` (7.10). Design finished 2026-12-28 (Andre). What the plans added, such as the functions for kernel modules and the library that encrypts: `modules/kernel/settings.md`.

- **What there is** (DECISIONS "`/settings/system` is for the kernel, the rest for programs"): `/settings/system` has the settings of all the kernel modules; every other database in `/settings` belongs to a program, such as `/settings/editor`, except `/settings/secrets`, which all share.
- **Where they are kept** (DECISIONS "Settings are kept in two folders, `/rom/settings` and `/sd/settings`"): the defaults in `/rom/settings`, and in `/sd/settings` only the fields the user changed. Each database in `/settings` is made from the two files with its name.
- **Changing**: `set` writes the user's value, `unset` removes it, and the default comes back if there is one (DECISIONS "`unset` brings back the default").
- **Kernel modules** (DECISIONS "A module reads and saves its own settings"): each reads its part of `/settings/system` at startup and brings a value out of range back into it. A change in `/dev/audio/settings` goes to `audio`, which limits it, applies it and saves it. Each module decides which of its settings are saved: the volume is, a video mode that a game switched to is not. `settings` checks nothing. It saves once the value has been still for 2 seconds (DECISIONS "A module saves a setting after 2 seconds without changes").
- **A change made directly in `/settings/system`** counts at the next start (DECISIONS "A direct change in `/settings/system` counts at the next start"). A module that needs one at once waits for changes of that key: `system` does, for the time zone.
- **Defaults of programs** (DECISIONS "A program gives its defaults in its code"): our C library has functions that read a setting and take a default, used when neither the card nor `/rom/settings` has the key. So a program copied to the card needs no file of defaults, and `/settings/<program>` shows only what was saved or is in the ROM.
- **Without a card**, the defaults apply and saving is an error (DECISIONS "Without a card, saving a setting fails").
- **Secrets** (DECISIONS "`/settings/secrets` is encrypted on the card"): `/settings/secrets` is a database like the others for programs, which see the real values; only its file in `/sd/settings` is encrypted. The kernel makes a random key on first use and keeps it in the NVRAM. It protects a card that is lost, copied or read on a PC; not against someone who has the whole computer, nor against a program running on it.
- **The Wi-Fi password** is in `/settings/secrets`. `net` reads it and gives it to the driver when joining; the ESP keeps no copy (`WIFI_STORAGE_RAM`), so `settings` has no special case for it.
- **Not a setting**: the keys of paired Bluetooth devices, which `bluetooth` keeps in the NVRAM ("Wi-Fi control and Bluetooth control").
- **The small choices**: DECISIONS "The small choices of `settings`": the parts of `/settings/system`, file names, combining the two files, mistakes in a file, the start, secrets that can't be decrypted, known networks, comments.

### Devices

The card's sectors are a block, `/dev/sd/data`, below the files in `/sd` (Andre's idea, 2026-12-24); its size, name and serial number are in `/dev/sd/settings`. Both are only read (`modules/kernel/fs.md` "The raw card is in fs, and only read (7.11)").

All decided, except what is marked "to define" or "to test":
- `/dev/keyboard/events`: key events as short text (DECISIONS), for one reader. The codes, the repeats and the rest: `modules/kernel/input.md`.
- `/dev/mouse/events`: one short text message per event (DECISIONS), with steps or, for tests, a position (DECISIONS "The mouse can also give a position").
- A device with settings is a folder with its data and its `settings` (DECISIONS).
- `/dev/bluetooth`: `nearby`, `paired`, `settings` and `first_keyboard`. How a program pairs, the start without a keyboard, and kshell's `pair`: `modules/kernel/bluetooth.md`. Tested with one keyboard (2.4.3, "Radio").
- `/dev/i2c`: a folder for each chip, such as `0x68`, with `registers` (a block) and `data` (a stream). The codec and the monitor can only be read (`modules/kernel/i2c.md`).
- `/net/wifi`: `nearby` and `known`, as Bluetooth (DECISIONS).
- `/dev/audio`: `midi` for notes and the beep, `data` for samples as a WAV stream, and `settings`; the kernel mixes what several programs play: `modules/kernel/audio.md`.

### Memory of a program

A program starts with 64 KB and grows in pieces, each twice the one before (DECISIONS). Shared blocks are apart.

**Memory protection: the trial** (measured 2026-12-27, `bringup/protection`, IDF 6.1.1, core 0). It works whole: a program in user mode reaches only its code, variables and stack. Two things of ours are needed, the chip's module of permissions (PMS) and a table of vectors, both small. Andre's answer: build all of it (`modules/kernel/platform.md` "Memory protection after the trial (5.1.4.2)").
- **Refused**, each as a fault with the address: reading and writing the kernel's variables, both heaps, another program's memory and the kernel's code, also through the addresses without cache; the flash, address 0, the peripherals' registers and the interrupt controller; jumping into the kernel, another program or its own variables and stack; writing its own code or outside its part of the stack; machine-mode instructions. For some registers the fault's `mepc` is one instruction off, but the address is right.
- **What the bootloader locks**, on core 0 only: entries 0 to 3 and 27. On core 1 it leaves the list empty.
  - 0, the interrupt controller: closed to user mode anyway, by the controller itself.
  - 1, the core's own modules (stack guard, cache, monitors): open to programs. Clearing user mode's bits for them in `PMS_CORE0_UM_HP_PERI_PMS_REG0_REG` closes it, so no bootloader of ours is needed. Tried on the stack guard's module; the bits of the cache and the others were cleared too, but not tried one by one.
  - 2 and 3, the ROM: programs can read and run it. It has no secrets.
- **The list that worked**, all unlocked: 5 and 6 the program's code (`TOR`, read and run), 7 its variables, which begin where the code ends (read and write), 8 and 9 its stack (read and write), 10 the peripherals' registers (nothing, hiding 27). Every other entry is empty: user mode is refused what no entry has. A "refuse everything" entry must not be there, since it would also switch off the kernel's entries after it.
- **Entries left**: 21. The shared page of the gate takes 1, and the lock of the kernel's own code and constants 8, as today. The kernel's code in the internal memory takes 4 more (5.1.4.2). So 8 stay for a program's further pieces of memory (7.8), one each, if their sizes are powers of two and aligned.
- **The lock of the kernel's code** (`protection.c`) also holds for programs: they can't write there, but can read it and run it, without the kernel's rights. The chip has no register to make it the kernel's only (`mseccfg`).
- **Interrupts and changes of thread**: two programs that check their memory, registers and floating point, a kernel thread and a timer, 60 s and 331,000 changes, nothing damaged. Hardware loops work too. FreeRTOS gives the next thread the `mstatus` of the interrupted one, and with it its mode: with IDF's vectors, `--wrap=vTaskSwitchContext` must keep each thread's own (`traps.S`). With ours it isn't needed, as FreeRTOS never sees user mode.
- **A wild `sp`**: with IDF's vectors, 172 bytes of the kernel's memory were damaged. With ours, none, also with `sp` at 0 or in the peripherals, and `gp` and `tp` can have anything. 21 instructions on the way in and 16 on the way back (4 more for an interrupt of the kernel): `mscratch` holds the kernel's part of the stack while a program runs, the registers go there, and IDF's handlers go on as always.
- **For whoever writes the vectors**: the table must be in the program's image, not filled at run time (it is read as instructions, past the data's cache). And a call must leave the trap by `mret`: with a jump, core 0 got no more interrupts, 3 times of 3; why isn't known.
- **The kernel's part of the stack** was above the program's, in the same stack. Then the guard's limits and FreeRTOS's struct don't change at each call, as they do in today's gate.
- **Times**, averages of 100,000: a call by `ecall` 0.35 us with our vectors and 0.86 with IDF's; a direct one that changes stacks 0.30 (a short version; the real gate takes 0.6). A change of thread 4.1 us, and 0.14 more with the areas.

### Communication between programs (IPC)

A program's folder (DECISIONS), as sketched so far:

```
/proc/12/
    info        database   name, path, state, memory, parent, cpu (read-only)
    settings    database   priority, memory limit
    pause       empty      present while the program is paused; creating it pauses, removing it continues
    signals     stream     "stop", "ended 14 0": same format for all programs; always there
    shared/                what the program created (`modules/kernel/ipc.md`), such as
        windows database
        pixels  block      shared memory
    jobs/1      database   a copy or move in progress: action, from, to, done, total
    threads/2/             a thread's folder, with a `shared` of its own
```

If it registers a name/id such as `player/1`, `/proc/player/1` is a link to `/proc/12` for as long as it runs (DECISIONS).

Open:
- Links (a name that leads to a resource elsewhere) exist in the kernel's folders and on the card; there, FAT's "hidden" mark is a link and "system" an executable (DECISIONS). Some computers leave hidden files of their own on a card (macOS does): a hidden file whose content isn't a path has to be treated as an ordinary file.

### PC link

With it, tests on a PC do everything a user can, with keyboard and mouse, and look into all of the system: the kernel, the WM, the applications (DECISIONS "Tests over the PC link do everything a user can do"). It goes over the Type-C cable or, in the emulator, a socket. Design finished 2026-12-27 (Andre; 3.8).

- **What it carries**: the calls a program can make, those for resources and those of the module `introspection` (DECISIONS "The PC can make the calls a program can make").
- **Its place**: almost all tests use it, and Claude looks into the running system with it; kshell is mostly a tool for the user (DECISIONS "The PC link is for tests, kshell for the user").
- **The module `pc-link`** is the board's side. It is at the top of the kernel's modules, beside `resolver`, and programs can't use it (DECISIONS "The PC link is a kernel module, `pc-link`"; the diagram in `doc/internals/README.md`).
- **The protocol's document** will be `doc/internals/pc-link.md` (DECISIONS "The PC link's protocol has its own document").

What a test does, and how:

| A test wants to | How |
|---|---|
| Read, write, list and remove files | paths, such as `/sd/song.mp3` |
| Start a program, feed it input, read its output, stop it | `process_start`, then `/proc` |
| Type and use the mouse | `/dev/keyboard/events`, `/dev/mouse/events`; `@412 230` puts the pointer at a position (DECISIONS "The mouse can also give a position") |
| See the screen | `/dev/screen/screenshot` |
| Find buttons and fields | the list of widgets that the GUI library in each program gives; the click is a real mouse event (DECISIONS "Tests find widgets by name, and click them with the mouse"). How the list reaches the PC is left for the WM or the widget library ("Window manager" below) |
| See or change the kernel's inner values, run its actions | `introspection` |
| Run one of the kernel's own tests | a call that only the PC has: it sends the test and runs it ("Tests outside the kernel", below) |
| Read the log | text on the cable as it happens; `/dev/log` for earlier lines |
| Set the clock | `/dev/clock` |
| Restart, turn off | "restart" or "off" to `/dev/power` |
| Restart when it is stuck | from outside: the PC pulls the board's reset line, or kills the emulator and starts it again |
| Take the card out, put it back | only in the emulator, with an image as the card: the PC moves the file away and back |
| Cut the power | only in the emulator: the PC kills it and starts it again |
| Make a device stop answering | a kernel test with fake drivers (DECISIONS "No `/dev/emulator`: tests cause faults from outside") |

Tests (the points without a reference: DECISIONS "The PC link's last choices"):
- **One way to run them**: the PC asks for a test, it runs on the Nano or in the emulator, and the PC gets its result or looks for it with `introspection`. A test that is better run from the PC does its steps from there; whoever writes it chooses (DECISIONS "The PC link asks for a test, and the board runs it").
- **The kernel's own tests** are files outside the kernel: "Tests outside the kernel" below. The build for daily use has `pc-link` too (DECISIONS "The build for daily use has `pc-link` too").
- **The answer** to a kernel test says whether it passed, with one line of text; details go to the log.
- **Speed** (Andre: the tests must be fast): test programs are copied to `/tmp`, without flashing; the board compares a picture by itself, and sends it only when it is wrong; tests wait for events, never for a fixed time; the board restarts only for tests that need it. The limits stay: DECISIONS "The board's tests: at most 5 minutes" and "The whole battery in under 5 minutes, with the board's tests at the same time as the PC's". On 2026-12-27 the board's 50 tests took 75 s, plus 22 s to flash.
- **After a crash** the link is dead: the PC tool shows the crash report, and Claude looks further with kshell commands from a script.

It never has a command that only the PC can use. It starts programs with the same call as programs do ("The module `process`", above).

The board is restarted by writing "restart" to `/dev/power` (DECISIONS).

#### Tests outside the kernel

Designed 2026-12-30 (Andre). The small choices are in DECISIONS "Tests outside the kernel: the small choices".
- No test is linked into the kernel. Each is a file on the PC, which sends it over the link; the kernel puts it straight into the PSRAM where it will run, and runs it with its own rights (DECISIONS "The kernel's tests are outside the kernel", "The PC sends each test over the cable").
- It calls the kernel's functions by their addresses, which the PC fills in, and is refused by any other build of the kernel (DECISIONS "A test fits only the kernel it was built for").
- A test that needs a start with nothing else running, or fake drivers, gets it by a restart that the PC asks for, in which only the link starts (DECISIONS "The kernel restarts empty when the PC asks").
- The emulator does the same, and `emulator-tests` goes (DECISIONS "The emulator's tests leave the kernel too"). The programs of `test/pc/`, which test the emulator from outside, stay as they are.

#### The protocol

Task 3.1. The numbers and the points without a reference are Claude's picks, which Andre agreed to (DECISIONS "The PC link's small choices").

What is on the cable:
- **Text and packets**: the log is plain text, and so are kshell's text and keys; the link's data goes in packets between them (DECISIONS "The Type-C cable carries plain text, with the PC link in packets", "Kshell stays plain text on the cable").
- **A packet** starts and ends with a zero byte. Its inside is encoded with COBS, which leaves no zeros in it, and text never has one. It carries one message, up to 4 KB and 128 bytes for the request (about 14 ms on the cable), and ends with a CRC-32.
- **Half a packet**: if nothing more of it comes for 100 ms, it is dropped and what follows is text again, so a crash in the middle of a packet doesn't hide its report: the PC side shows the text that came right after the broken part.

Lost packets and pace:
- Packets are numbered and confirmed. A missing or damaged one is sent again, and none is acted on twice, so a resend never starts a program twice.
- At most 2 packets (8 until 3.10) may be on the way without confirmation, in each direction. Both sides always have room for that many. A packet is confirmed when its message is taken, so a slow receiver slows the sender down.
- How: `modules/kernel/pc-link.md` "Small choices of the packet code".

The connection:
- **One PC program at a time** (DECISIONS "One PC program at a time on the cable").
- **Hello**: the PC tool starts with a packet that has its version of the protocol, without resetting the board. Another version gets a clear error. A new hello closes whatever an earlier tool left open. Watching the log or using kshell needs no hello, and the board sends no packets before one.
- **Signs of life**: when idle, each side sends one every second. After 5 s of silence the other is considered gone.
- **The PC is gone**: the board closes what it had open and ends the programs it started, except those started to stay (DECISIONS "Programs started from the PC end with the link").
- **The board restarts or crashes**: the PC tool says so, shows the crash report and ends with an error. It doesn't resume.

Requests:
- Each is one of the calls programs use, with a number that its answer repeats; answers come in any order (DECISIONS "The PC link takes several requests at once, numbered"). At most 32 are open at once; one more gets an error.
- **While kshell is open** the link stands still, and goes on when it closes (DECISIONS "The cable is in one of two states"). The board says so with a packet first, so the PC doesn't take the silence for the end.
- Nothing is compressed: a full screenshot takes about 2 s.

The emulator uses the same packets and code, over its local socket, which carries all that the cable does (`modules/kernel/pc-link.md` "In the emulator the socket is the whole cable").

The calls one by one, and how what the PC started ends: `modules/kernel/pc-link.md`, "Small choices of the calls for resources (3.5.3)".

### Window manager

Split between the kernel and an application, which also manages the fonts (DECISIONS "Windows are split between the kernel and the WM", "The WM manages the TrueType fonts"). Claude's proposals, not agreed yet (Andre: later):

- **Fonts**: the WM draws each letter once into a shared block (a glyph cache); programs copy the letters from it into their own framebuffers and ask only for the missing ones. A program running without the WM brings its own font.
- **Input**: the kernel delivers keys and clicks to the right window; the WM chooses the focus and gets the clicks on title bars and its own shortcuts.
- **Mouse pointer**: drawn by the kernel, so it stays smooth when the WM is busy.

- **Offscreen window buffers** (decided: DECISIONS "The module `windows`", now `screen`; how they are copied is still a proposal. Andre's idea, 2026-12-23: use the 2D acceleration for them). Each window's framebuffer (DECISIONS "Windows are split between the kernel and the WM") stays whole in PSRAM, and the kernel copies to the screen only the visible rectangles that changed. Moving or uncovering a window needs no redrawing by its program. The 2D-DMA would make the copies, with `memcpy` for small rectangles and as the fallback (measured in 2.2.5, `modules/kernel/video.md` "Bring-up").
  - Memory is no problem: a window of 960x540 takes 518 KB.
  - Speed is the limit. At 960x540 the 2D-DMA may copy up to 18 MB/s, in small pieces spread evenly (2.2.5). By calculation, at that speed a 480x270 window takes 7 ms and the whole screen 29 ms, so only what changed is copied.
  - Dragging a 480x270 window at 60 steps/s works with the 2D-DMA (2.2.5): 4.9 ms per step in pieces without pauses, no buffer late, but the slowest at 90.7% of its time, just over the 90% rule. Some tearing when the window is at the top of the screen. With `memcpy` lines come out wrong.
  - A game at 2x in a window (18.4 MB/s at 60 frames/s) doesn't fit, so it is a game rectangle of the driver (`modules/kernel/video.md` "Decisions").

- **How a test on the PC gets the list of widgets** of a program or of the WM (DECISIONS "Tests find widgets by name, and click them with the mouse"): to design with the WM or the widget library (Andre, 2026-12-27). Andre likes this idea, not decided: the library creates a stream in the program's folder, such as `/proc/12/widgets`, and answers a question written there between two events, with the list of that moment. It costs almost nothing while nobody asks, and no answer means that the window is frozen. The alternative: a database there, always kept up to date, which can be read even when the program is stuck.

### Resources: notes for the discussion

A resource's types (stream, block, database) are ways to see the same data (DECISIONS). Claude's proposals, not agreed yet:

- **It says what it is.** Each resource declares which of the three it has, and anyone can ask. An operation on a type it lacks fails with one clear error.
- **The calls** are settled, in `modules/kernel/resolver.md` "The calls of programs". Each type has its own open, close and handle type (DECISIONS), so the C compiler catches a stream call on a block. `res_info` describes what is open, by its handle.

- **From an open stream to its settings**: they are separate resources (DECISIONS), but POSIX's `tcsetattr`, `setsockopt` and `ioctl` get an open descriptor and no path. The library asks `res_info` for the path with which the descriptor was opened, also for those a program was started with, and finds the settings from it.
- **POSIX settings calls are translations**: `tcsetattr`'s fixed structure becomes changes of the matching keys and one `res_flush`, all or nothing. Settings POSIX has no call for are reached with the `db_` calls.
- **Folders** are databases (DECISIONS). `db_set_empty` and a flush make a new name in one, and opening makes a file (`modules/kernel/resolver.md`). `db_move` renames a key, or moves it to another database, and can replace what exists in the same step, as POSIX's `rename` needs (`modules/kernel/resolver.md`). Between two devices files are moved with `file_move` (`modules/kernel/copy.md`). The entry of a resource describes it (type, size, date; DECISIONS), not its contents. POSIX promises that a rename or move is one step; FAT can't fully guarantee it in a power cut.
- **Names**: files, devices and running programs share one tree (DECISIONS). The kernel owns `/`, with `/proc`, `/sd`, `/rom`, `/tmp`, `/shared`, `/dev`, `/settings` and `/net` (DECISIONS); more are added as the design goes. Open: whether windows are in it too. Links such as `/bin` can give POSIX software the paths it expects. Programs can't create them in `/` (DECISIONS "The resolver's small choices"), so the kernel registers them at the start: `/bin`, `/lib` and `/home` (`modules/kernel/posix.md` "The links in `/` for ported software"). To look at later: flash encryption.

A flush applies all the changes, or none (`modules/kernel/resolver.md` "A flush is a commit"). The kernel turns a database into TOML or JSON text and back (DECISIONS).
- **POSIX**: `read`, `write` and `lseek` use the stream, which has the position; `pread`, `pwrite` and `mmap` a block of the same file, which the library gets with `block_from_stream` when it needs it. A database therefore opens in an editor such as vi as its text, TOML or JSON (DECISIONS "The name of a file says if it is TOML or JSON").
- **Files** open as a stream, a block or a database (DECISIONS). Claude's proposals that follow from it:
  - A file's database is its *contents*. Its size, date and marks are in its entry in the folder (DECISIONS); that is POSIX's `stat`. Of what is open, `res_info` tells the same (`modules/kernel/resolver.md` "What is open can be described, and gives a block").
  - An open file has a position, kept by the kernel and shared by every program it was handed to (DECISIONS). A file opened again starts at the beginning. Only an open stream has it (`modules/kernel/resolver.md` "Only streams have a position"). `stream_move` moves it.
  - `db_open` on a file that isn't valid TOML or JSON, whichever its name says, fails and says at which line.
  - The kernel reads and writes the text. Programs that open the same file share one database, each with its own changes until its flush (DECISIONS).
  - On the FAT card a database is its TOML or JSON file, written whole on close or on `res_flush` (DECISIONS). A flush writes only the changes made through that open database, and others see them from then on (`modules/kernel/resolver.md` "Changes are seen by others after the flush"). How it is saved: `modules/kernel/resolver.md`.
  - A comment is a property of its key, not visible in JSON (`modules/kernel/resolver.md` "Databases").

## Modules

| Module | Summary |
| --- | --- |
| [Drivers](modules/kernel/drivers.md) | What all drivers share: the list, their devices, restarts. The interface of each device type. |
| [fs](modules/kernel/fs.md) | Files on the cards, each card an instance with its own path, and mounting. |
| [format](modules/apps/format.md) | Kshell's command that prepares a card as FAT32 or exFAT. |
| [sh](modules/apps/sh.md) | The Unix shell of Ace, for the ported programs that call one. |
| [tools](modules/apps/tools.md) | The shell tools of `/rom/bin`, such as `ls` and `grep`: sbase, others' and our own. |
| [terminal](modules/apps/terminal.md) | The program that shows another in the text mode and gives it the keys, and its core with libvterm. |
| [play](modules/apps/play.md) | The program that plays sound files from the shell. |
| [i2c](modules/kernel/i2c.md) | `/dev/i2c`: the chips on the I2C bus, for programs. |
| [introspection](modules/kernel/introspection.md) | Kernel calls for debugging: the values and actions of every part, for one program and the PC link. |
| [Kshell](modules/kernel/kshell.md) | The small shell beside the kernel: the terminal, typing, the `less` mode, the commands. |
| [Parts](modules/kernel/parts.md) | Every driver and module in one list, with its status, counts of errors, values and actions. |
| [Platform](modules/kernel/platform.md) | The platform interface and its versions for the PC and the Nano; the kernel's start, log and crash. |
| [pc-link](modules/kernel/pc-link.md) | The PC link: the packet code that both sides use, and the board's side. |
| [POSIX](modules/kernel/posix.md) | Every POSIX function checked against the kernel: what works, what the kernel lacks, what can't work. |
| [process](modules/kernel/process.md) | Running programs: the list, the numbered kernel calls, and later `/proc` and what each has open. |
| [ramdisk](modules/kernel/ramdisk.md) | The files of `/tmp`, in memory. |
| [resolver](modules/kernel/resolver.md) | How programs reach everything by a path: finding it, streams, blocks, databases, TOML and JSON, and how a module gives what it has. |
| [rom](modules/kernel/rom.md) | The read-only files of `/rom`, in an image in the flash. |
| [copy](modules/kernel/copy.md) | Copies and moves of files and folders between any two places, and their jobs. |
| [audio](modules/kernel/audio.md) | `/dev/audio`: MIDI notes with AdLib instruments, samples as WAV, the beep, and the mixer. |
| [net](modules/kernel/net.md) | `/net`: connections, servers, UDP, names, ping, Wi-Fi, the computer's name and the clock from the internet. |
| [settings](modules/kernel/settings.md) | `/settings`: the defaults and the user's values, the encrypted secrets, and what kernel modules use to read and save theirs. |
| [bluetooth](modules/kernel/bluetooth.md) | `/dev/bluetooth`: searching, pairing, the paired ones in the NVRAM, and the start without a keyboard. |
| [Video](modules/kernel/video.md) | VGA output: pins, resistor DACs, palette, modes. |
| [Screen](modules/kernel/screen.md) | `/dev/screen`: the text that programs write on the monitor; later the pixels and the windows. |

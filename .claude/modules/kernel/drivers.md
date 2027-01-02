# Drivers

What all drivers share, and the interface of each device type. What it does: `doc/internals/drivers.md`. Why it is so: DECISIONS "Drivers: device types, layers and restarts (5.2)" and the entries on each type; `design.md` "Drivers".

## Code map

| File | What it has |
|---|---|
| `kernel/driver.h` | The interface: `Driver`, `Device`, `DeviceEvents`, and the calls for the platform, the drivers and the modules |
| `kernel/driver.c` | The thread "drivers": starts, stops, restarts and their steps, and the requests of other threads |
| `kernel/device.c` | Devices that come and go, and the calls to them; the modules' table, and who borrowed their devices |
| `kernel/driver_internal.h` | Shared by those two only |
| `kernel/error.h`, `error.c` | The errors and their texts |
| `kernel/part.h`, `part.c` | The status and counts of each driver, and the lock of all this: [Parts](parts.md) |
| `kernel/devices/*.h` | Each type's two structs, calls and events |
| `platform/pc/drivers.c` | The emulator's list of drivers |
| `platform/pc/disk.c` | The emulator's SD card, an image file |
| `platform/pc/network.c`, `network-thread.c`, `network_internal.h` | The emulator's network: the calls for TCP, UDP and ping; the list of connections and the thread that sends their events |
| `platform/pc/network-names.c`, `network-interfaces.c` | Its names, a thread for each search; its two interfaces and the cable |
| `test/kernel/network.c`, `test/network-common.h` | TCP and UDP on `127.0.0.1`, for the emulator and the Nano; the helpers it shares with `test/pc/network.c` |
| `test/kernel/network-names.c` | Names, ping and the list of interfaces without a network, for both |
| `test/pc/network.c`, `network-names.c` | What needs Linux's sockets, and the low ports; names, ping, interfaces and the cable |
| `platform/nano/network.c`, `network_internal.h` | The Nano's network over lwIP: the list of connections, errors, values, start and stop |
| `platform/nano/network-tcp.c`, `network-udp.c` | Its TCP and UDP: the calls, and lwIP's callbacks, which send the events |
| `platform/nano/network-names.c`, `network-ping.c` | Its searches with lwIP's DNS; its pings, all over one `raw_pcb` |
| `platform/nano/network-interfaces.c`, `network.h`, `test/nano/interfaces.c` | Its two interfaces: addresses, name servers, which one is used; what the drivers of Wi-Fi and Ethernet call; the test, with two that throw away all that is sent |
| `platform/pc/wifi.c`, `test/pc/wifi.c` | The emulator's invented Wi-Fi, which connects the network's `wifi` interface |
| `platform/pc/bt.c`, `test/pc/bt.c` | The emulator's invented Bluetooth and its four peers |
| `platform/pc/input.c`, `test/pc/input.c`, `input-events.h` | The emulator's keyboards and mice: the PC's and the Bluetooth ones |
| `platform/pc/rtc.c`, `nvram.c` | The emulator's clock and NVRAM, kept in its folder; `file_save` in `folder.c` writes their files |
| `test/kernel/drivers.c` | Everything with fake drivers, in one start and one stop, with what each case counts |
| `test/kernel/borrow.c` | Borrowing devices, also while they come, go and restart |
| `test/kernel/drivers-empty.c`, `drivers-early-stop.c` | An empty list; stop before start |
| `test/kernel/devices.c`, `devices-network.c`, `devices-other.c`, `devices.h` | The device types' headers, with a fake driver and module for each |
| `platform/pc/sound.c` | The emulator's sound: the pace, the volume and the WAV file |
| `platform/pc/speaker.c`, `speaker-none.c` | The PC's speakers, with SDL3 and without it |
| `test/pc/disk.c` | The emulator's SD card, taken out, swapped and damaged |
| `test/pc/sound.c` | The emulator's sound, checked in its WAV file; `window.sh` runs it with speakers too |
| `test/pc/rtc.c`, `nvram.c` | The emulator's clock and NVRAM, with restarts and files changed by hand |
| `test/pc/misuse.c` | What must end in a kernel crash |
| `platform/shared/hid-keyboard.h`, `.c`, `hid-mouse.h`, `.c` | From the reports of a USB or Bluetooth keyboard or mouse to events; used by the Nano's USB drivers |
| `platform/shared/hid-item.h`, `.c` | The items of a report description, for those two |
| `platform/nano/drivers.c` | The Nano's list of drivers |
| `platform/nano/i2c_bus.c`, `test/nano/i2c.c` | The Nano's I2C bus, tested with the codec; `i2c_bus_exchange` in `nano.h` is for the drivers above it |
| `platform/nano/sound.c`, `es8311.c`, `es8311.h`, `test/nano/sound.c` | The Nano's sound: the I2S channel, the pieces and the amplifier; the codec's registers; the test hears it with a second I2S port |
| `platform/shared/tone.c`, `tone.h` | The samples of the action `tone`, for the Nano and the emulator |
| `platform/shared/edid.c`, `edid.h`, `test/pc/edid.c` | What a monitor says about the Nano's two modes, from its EDID |
| `platform/nano/graphics.c`, `test/nano/graphics.c` | The Nano's driver `graphics`: the modes, the pictures, the copies, the text mode, the repairs and the values; the test reads the signal on its pins |
| `platform/nano/video.c`, `video.h` | Its signal: the panel on core 1, the lookup of the colors, or the lines of text (`text-lines.c`), in the interrupt, and how late it is |
| `platform/nano/test-picture.c`, `test-picture.h` | The picture of the action `test_picture`, line by line |
| `platform/nano/rtc.c`, `test/nano/rtc.c` | The Nano's clock, the chip's own, tested through a restart by software |
| `platform/nano/nvram.c`, `test/nano/nvram.c` | The Nano's NVRAM, over IDF's NVS, tested in the board's real one |
| `platform/nano/usb.c`, `usb.h`, `test/nano/usb.c` | The Nano's driver `usb`: keyboards and mice of the USB-A port, its threads, start and stop |
| `platform/nano/usb-keyboard.c`, `usb-mouse.c`, `test/nano/usb-input.c` | The Nano's drivers `usb_keyboard` and `usb_mouse`, on `usb`; the test restarts all three, and sets the lights meanwhile |
| `platform/nano/usb-port.c` | The port and Espressif's USB host library, for `usb.c` only: the two bits, the power, removing the library |
| `platform/nano/c6.c`, `c6.h`, `test/nano/c6.c` | The Nano's driver `c6`: the link to the ESP32-C6, connecting and stopping in threads of their own |
| `platform/nano/bt.c`, `bt.h`, `bt-nimble.c`, `test/nano/bt.c` | The Nano's driver `bt`: the radio, the search, and what the radio does when, in the thread `bt`; NimBLE's start, stop and searches |
| `platform/nano/bt-pairing.c`, `bt-paired.c`, `test/pc/bt-radio.c`, `test/nano/bt-pair.c` | One pairing; the paired peers, their keys and coming back. No NimBLE, so tested on the PC with an invented radio; the board's test has a part by hand |
| `platform/nano/bt-link.c` | NimBLE's connections and its list of keys, for those two |
| `platform/nano/bt-hid.c`, `bt-gatt.c` | What a connected keyboard or mouse is, its reports and its lights, in the thread `bt-hid`; the requests to NimBLE that this takes, the only part with NimBLE's types |
| `platform/nano/bt-keyboard.c`, `test/pc/bt-keyboard.c`, `test/nano/bt-keyboard.c` | The Nano's driver `bt_keyboard`; both files on the PC with invented peers; the restarts on the board, and a part by hand |
| `platform/nano/bt-found.c`, `test/pc/bt-found.c` | What a search heard, put together by address; no NimBLE, so tested on the PC |
| `platform/nano/wifi.c`, `wifi.h`, `test/nano/wifi.c` | The Nano's driver `wifi`: what the module wants, and the thread `wifi`, which makes the C6 do it; the test, with a real network |
| `test/nano/real-network.h` | The name and password of the real network, for the tests that join it |
| `test/nano/network-speed.c`, `network-speed.py` | `make nano-speed`: how fast `network` is over Wi-Fi, by hand; the board's side and the PC's |
| `platform/nano/main/idf_component.yml` | The versions of Espressif's libraries (USB, `esp_hosted`), with `platform/nano/dependencies.lock` |
| `test/nvram-common.h` | What the tests of both NVRAMs share |
| `test/pc/hid.c` | Both, with the standard's descriptions, others by hand and random ones |
| `platform/nano/sd.c`, `sd.h`, `sd-crash.c`, `test/nano/sd.c` | The Nano's driver `sd`: the microSD card, and its crash calls |

## Decisions

- **2026-12-25, The driver below is tried before giving up.** (Andre.) A driver that asks for a restart again within 60 s has the driver below restarted too, one further down each time, and fails only after the last. Why: a stuck I2C bus could fail the codec without ever being restarted. Replaces the rule of 5.2.1's plan. A restart by hand (`driver_restart`) begins the steps anew.
- **2026-12-25, A restart by hand and the restart's reach.** A restart covers every driver that uses the restarted one, also the failed ones. `driver_restart` returns a failed start's error instead of going further down: the person asked for that one driver.
- **2026-12-25, Mistakes in using the drivers crash the kernel.** A list where a driver comes before the one it uses, a second `drivers_start`, or a module registered after it. The thread "drivers" never ends, so that waking it is always safe.
- **2026-12-25, `DEVICE_CALL` and `DEVICE_EVENT`** (`kernel/driver.h`) make the inline functions, so the cast from the common struct is written once. Any call a driver leaves NULL answers `ERROR_NOT_SUPPORTED`, not only an optional one; a module must give all its event functions.
- **2026-12-25, Callers' mistakes the approved comments left open** (a volume above 100, an NVRAM name or value of a wrong size, an I2C exchange over 4096 bytes, an unknown network interface or screen mode) are `ERROR_BAD_REQUEST`, so they never restart a driver.
- **2026-12-25, The emulator's SD card as an image (6.4).** (Andre, Claude's picks.)
  - Only the disk driver, with one card. `/sd` comes with the file system module.
  - `--card FILE`, `make run CARD=FILE`; without it the slot is empty. (Changed by 6.5: `fs.md` "The emulator's card as a PC folder".)
  - The emulator never creates or formats an image. Why: Linux's `truncate` and `mkfs.fat` do it.
  - Moving or renaming the file takes the card out; a file back at that path puts one in. Why: it works as a real slot, and tests can do it from outside.
  - A missing file at start is an empty slot with an error in the log. Rejected: refusing to start, because a restart with the card out must work. A file that can't be a card (not an ordinary file, empty, not a multiple of 512 bytes) is refused.
  - A second emulator with the same image is refused. Why: both writing would destroy the card.
  - A file without write permission is a read-only card. A call on a card already swapped is `ERROR_GONE` even if it is a write to a read-only one. Why: read-only is known only of the card that is in now.
  - Writes go to the file at once, and a flush waits for Linux's disk. So `kill -9` loses nothing; losing unflushed writes, as a real power cut may, is tested in `test/pc/fs-cuts.c`.
  - The serial number is the file's inode, so a copy is another card.
  - No crash calls until the task that saves the log on a crash.
- **2026-12-25, The emulator's other devices (6.6).** (Andre, Claude's picks.)
  - Two network interfaces: `ethernet`, a cable that is always in, and `wifi`, connected only while an invented network is joined (Andre). Both lead to the PC's connection. Why: the network works before any Wi-Fi module exists, and what programs do without a connection can still be tried. Rejected: Wi-Fi only; a network that ignores the Wi-Fi.
  - With neither connected, open connections break at once and new ones are "unreachable"; `127.0.0.1` still works.
  - Servers can be reached from the PC's network, as the board's. Ports below 1024 get 8000 added, `--port-offset` changes it; a connection to `127.x.x.x` gets it too, so that a program finds a server of the same emulator. Other addresses never change.
  - The interfaces show the PC's addresses. A fixed address is only remembered and shown.
  - The RTC is the PC's time plus a difference, kept in the emulator's folder. Why: a battery would keep it. Replaces "starts from the PC's" of "The emulator's defaults", which would forget it.
  - NVRAM: a folder with one file per value. Why: they can be read and deleted by hand. Its total size has a limit, so that "full" can be tested.
  - Sound has the Nano's format, and plays only with the window, always at the same pace. `--sound-file` writes it to a WAV file. Why: Claude and the tests can check it without hearing it. A PC without sound is a log line.
  - Invented Wi-Fi networks, one for each result of joining. Invented Bluetooth keyboard, mouse and a peer that refuses; the keyboard "types" the number by itself. Paired, they are a second keyboard and mouse that only tests move. The window's own aren't Bluetooth (replaces "count as connected" of "The emulator's defaults").
  - Faults are C functions in `pc.h`, for the tests (DECISIONS "No `/dev/emulator`: tests cause faults from outside").
- **2026-12-26, The emulator's TCP and UDP as built (6.6.3.1).**
  - `send` after `end_sending` answers `ERROR_BAD_REQUEST`. Why: Linux answers it like a broken connection, which would also stop the receiving side, for a mistake of the caller.
  - `end_sending` while still connecting is kept and done once connected. Why: Linux's `shutdown` then would give the connection up.
- **2026-12-26, The emulator's names, ping and cable as built (6.6.3.2).**
  - A connection broken by the cable is reset. Why: what was still to be sent must not arrive through a pulled cable. Later calls on it, also for its address and options, answer `ERROR_NETWORK_CONNECTION_LOST`.
  - `network_set_connected` marks the broken connections itself, and the thread only closes them and tells. Why: a cable put back at once must still break them.
  - Without a connection the thread also throws away UDP messages from outside. Why: left in Linux's queue, they would arrive once it is back.
  - The name of a `127.x.x.x` address is still looked up without a connection.
  - `set_interface` with `automatic` true ignores the other fields; a change to what is already set sends no event.
- **2026-12-26, The emulator's Wi-Fi as built (6.6.4.1).**
  - A search reports its first network after 100 ms, and one that was due before the search's end still comes when the thread is late. Why: every network is reported even on a busy PC.
  - "left" is also logged when another join, off or a restart leaves a network. Why: the log then pairs every "joined".
- **2026-12-26, The emulator's Bluetooth as built (6.6.4.2).**
  - A connected peer still in the list, but with other keys, stays connected. Why: only one left out of the list is forgotten.
  - `bt_fail_next_pairing` is used up by the next pairing that starts, also if it is then stopped.
  - A connected peer keeps its turn in a search, which passes without a report. Why: simplest.
  - `input_release_all` and `input_lights` are the PC's keyboard and mouse only. Why: the window uses them.
- **2026-12-25, The emulator's clock, NVRAM and sound as built (6.6.1, 6.6.2).**
  - A time set so far ahead that it runs past the largest number stays at that number.
  - The NVRAM's folder, if deleted by hand, is made again by a restart of the driver; until then saving answers `ERROR_NO_ANSWER`, which causes that restart. An empty file counts as no value, but `nvram_remove` deletes it and answers `OK`.
  - When the PC was too busy to end the pieces in time and none is waiting, the module gets one slot (5 ms) to deliver, without a gap event, and that slot isn't in the WAV file. Why: the module had no chance, and the file then has exactly the pieces and the gaps announced.
  - The first piece begins inside `sound_play`, not in the driver's thread. Why: a volume set right after it must not change it.
  - The window closes without `SDL_Quit`. Why: the drivers may still be playing.
- **2026-12-26, Borrowing devices as built (4.2.3).** Why it exists: DECISIONS "Kshell: how it is built (4.2)".
  - Each device remembers who was told of it, and whether somebody is being told now. A driver that adds or removes one during a borrow never waits for that: the thread that is telling then also tells of the removal. Why: a driver may hold its own lock in `device_remove`, and waiting could be a deadlock.
  - `DEVICE_EVENT` reads the table once. Why: between two reads a return could leave it without anyone.
  - A module may register while its type is borrowed, before `drivers_start`. Why: the order in which the kernel's parts start then doesn't matter.
  - Both calls also work after `drivers_stop` was called. Why: the borrower must have no device left after `devices_return`.
  - Meanwhile `driver_retry` says false at once for the module's `ERROR_GONE`, instead of waiting. Why: the return may take minutes.
  - A module knows its devices by its own list, not by `module_data`. Why: an event may come before `added_event`, with the other one's `module_data` still there.
- **2026-12-27, The Nano's I2C bus, RTC and NVRAM (5.4).** (Andre; the smaller ones are Claude's picks that he approved.)
  - The RTC is the P4's own clock for now, and says that the time can't be trusted after a reset or a power cut. Why: small, testable without parts, and `system` (7.9) gets a real clock. If 2.9.2 brings a DS3231, only the inside of the driver changes. Rejected: no `rtc` on the Nano until then.
  - The NVRAM uses IDF's NVS (`nvs_flash`). Why: it spreads the wear, survives power cuts, and our limits fit it. Rejected: a format of our own, more code for the hardest part.
  - Whether the time was set is a mark in `LP_STORE0`, a register that a reset erases together with the time (5.4.2). Why: after a reset IDF's clock just starts again from 0, and nothing else says so. A restart by software puts the time off by less than 9 ms, all that the measurement could tell.
  - 100 kHz for every chip on the I2C bus. Why: the EDID needs it, and the codec works at it.
  - A bus held low that the driver can't free makes it fail, with the line's name in the log, until a restart by hand. The rest of the computer goes on.
  - `do i2c_bus scan` lists the addresses that answer. Why: for what is plugged into the Qwiic connector.
  - What is read over I2C goes straight to the caller's memory, also in PSRAM (5.4.1). Why: IDF asks for internal RAM only with `CONFIG_I2C_ISR_IRAM_SAFE`, which is off; `test/nano/i2c.c` reads into both.
  - A lost time starts at 2000-01-01, as in the emulator.
  - An unreadable NVRAM is never erased by itself: the log says why, and `do nvram erase` empties it. The driver then runs without a device instead of failing, because a failed driver runs no action but `restart`.
  - A second lock covers a whole `erase` (5.4.3). Why: two at once, from kshell and the PC link, would add two devices, and the lock of the calls can't be held while a device is added.
  - The emulator's NVRAM stays at 16 KB. Why: less than the Nano's 64, so what fits there fits on the board.
- **2026-12-27, Reading HID reports (5.7.1).**
  - A keyboard's reports are read without their number, a mouse's with it. Why: so did the bring-up, one over Bluetooth and the other over USB (OPEN_QUESTIONS "A Bluetooth mouse's report number").
  - A key that a report has twice, or a modifier among the ordinary keys, is pressed only once. Why: the interface promises an event only when a key changes.
  - `test/pc/hid.c` puts each description and report right before a page that can't be touched. Why: `make test-memory` checks only the programs' accesses, and AddressSanitizer doesn't start on the Raspberry Pi.
- **2026-12-27, USB keyboard and mouse (5.7).** (Andre; the smaller ones are Claude's picks that he approved.)
  - The OS uses Espressif's `espressif/usb` 1.7.0 and `espressif/usb_host_hid` 1.3.0, as the test of 2.5.2. Why: everything asked of them worked there, with 39 KB of internal RAM, and they stay inside three drivers, so they can be changed later. The costs: the whole port at 12 Mbit/s, two bits of the chip set by our code, and a few of their internal errors crash the kernel. Rejected: TinyUSB, which says it can keep the hub at 480 Mbit/s, but was never tried here; worth it only for fast USB sticks on the keyboard's hub.
  - IDF downloads them at the first build, with exact versions in the repository. Rejected: a copy in `third_party/`, as FatFs.
  - The start doesn't wait for USB devices: they appear about a second later, as if just plugged in. This is an exception to "`start` announces what is already connected". Why: finding them takes that long, and the computer may have none.
  - Only interfaces that declare themselves a keyboard or mouse count; a device that is both appears as both. Anything else is ignored, with a line in the log.
  - Keyboards use the boot protocol: at most six keys at once besides the modifiers. Why: it is the same on every keyboard.
  - Failed transfers restart the driver above first, then `usb`, where every USB device goes and comes back.
  - `usb` opens the interfaces and keeps them open while the drivers above restart. Why: the library can't open one again after closing it, until it is unplugged.
- **2026-12-27, How the driver `usb` stops (5.7.2).** (Claude's, to make the plan's stop work.) The library's own thread switches the port off, after 100 ms without events (at most 1.5 s). Why: from another thread, the library, in the middle of a connection, forgets it and powers the port again, and removing it then crashed the kernel; and a hub that leaves while a device behind it is being added makes one of its asserts fail. The cost: every stop takes 100 ms more. The library is never removed while it has a device: that stop fails, with the step in the log, and needs a restart of the computer.
- **2026-12-31, What building the USB keyboard and mouse settled (5.7.3).** (Claude's picks.)
  - The two drivers start, stop, add and remove devices inside the thread `usb` (`usb_do`), with one lock each and not the plan's two. Why: with a lock held during `device_add`, a module that sets the lights in its `added_event` would wait for the thread `usb`, which could be waiting for that lock.
  - An interface is known by a number that is never used again, not by a pointer. Why: a call that comes late gets `ERROR_GONE`, never another keyboard.
  - Reports that can't start count as a failed transfer, so the same restart repairs both.
- **2026-12-27, The Nano's sound (5.9).** (Andre; the smaller ones are Claude's picks that he approved.)
  - The ES8311 is set up by our own code, a table of register values taken from `esp_codec_dev` 1.6.2, which worked in 2.6. Why: the library ignores some failed writes (`es8311_set_fs` always answers OK), and the restarts need to see them; we have one chip and one format. Rejected: the library, 770 lines for this chip plus its framework. Settles what DECISIONS "Codec software in the tests: Espressif's (2.6)" left open.
  - The clock is 160 MHz at 48,000 samples/s. Why: the video holds the APLL, Andre heard no difference, and 2.6.2 had no gaps with it.
  - The volume 0 is silent, 1 to 100 go evenly in dB from about -50 to 0. Why: it is the scale that Andre listened to in 2.6. It is 100 at start, until the module sets it.
  - The signal to the codec always runs, with silence when nothing plays; only the amplifier is switched. Why: so it was in 2.6, without clicks. The cost: 200 short interrupts a second.
  - `sound_play` copies the piece at once into one of 7 buffers, one more than the pieces held. Why: the module can be about 25 ms late, and in a gap there is still room for 6.
  - A kernel crash switches the amplifier off. Why: the hardware would repeat the last 35 ms until the restart.
  - The action `tone` plays 1 kHz for half a second, and is refused while something plays. Why: to try the speaker without a program. The module isn't told.
  - The test listens with a second I2S port of the P4. Why: the driver then needs no code for tests. Never tried before.
- **2026-12-28, The Nano's sound as built (5.9).** (Claude's, where the plan didn't work or didn't say.)
  - A piece that comes in the last 0.6 ms of a slot, with none waiting, waits inside `sound_play` for the next slot. Why: the DMA reads the start of a buffer up to 0.42 ms early (measured), and the first samples were lost, 8 times of 100. In normal playing it never happens. Rejected: leaving that slot empty, since 6 pieces would then not fit.
  - The interrupt goes by the address of the buffer that ended. Why: one that comes too late, for several buffers, would shift the count for ever.
  - The test starts only `i2c_bus` and `sound`. Why: the buffers of its listener took the internal RAM of `c6`, whose library then crashes the kernel. The second I2S port does hear the first on the same pins, and changes nothing there.
  - `crash:sound` calls `threads_freeze` itself and reads the pin. Why: kshell can't read registers after a real crash.
- **2026-12-27, Bluetooth keyboard and mouse (5.8).** (Andre; the smaller ones are Claude's picks that he approved.)
  - `BluetoothPeer` has the signal, and `bluetooth_pair` says whether the number is required; without it, the driver undoes the pairing. Why: the rule that a keyboard which can't type the number must be close (DECISIONS) is the module's, written once for all platforms. It requires the number unless the peer is close or the user chose it in the settings. Rejected: each driver applying the rule. A wrong number or a refusal gives `ERROR_BLUETOOTH_NOT_PAIRED` also when the number is required: `ERROR_BLUETOOTH_NO_NUMBER` says only that the peer couldn't prove itself (5.8.1).
  - Until the module `bluetooth` (7.16), Bluetooth keyboards work only in the tests, with a stand-in for the module. Rejected: a provisional module that pairs from kshell, mostly thrown away later.
  - Four drivers: `c6`, `bt` on it, `bt_keyboard` and `bt_mouse` on `bt`. Why: as USB's.
  - The computer's start doesn't wait for the C6 (about 2 s): Bluetooth appears when it is ready. An exception to "`start` announces what is already connected", as USB.
  - A stop that doesn't end in time leaves the driver failed until the computer restarts. Why: Espressif's hung once after a failed connection, and the rest must go on.
  - The OS never updates the C6's firmware: with a wrong version the log names `bringup/c6-update`.
  - 8 paired peers, 4 connected at once.
  - NimBLE can't search and wait for paired peers at once: a paired one heard during a search pauses it.
  - Only the module keeps the keys; NimBLE's saving in the flash is off. Why: two lists could disagree.
- **2026-12-31, How `bt_keyboard` is built (5.8.5).** (Claude's, where the plan didn't say.)
  - NimBLE's requests are in `bt-gatt.c`, apart from `bt-hid.c`. Why: 5.8.4 keeps NimBLE's types apart, so that the rest is tested on the PC.
  - While one peer is read, the lights of the others are set between two requests, and those that went are removed. Why: a held key could otherwise repeat until the reading ends.
  - A keyboard that refuses the lights gives `ERROR_NOT_SUPPORTED`. Why: it did answer, so `ERROR_NO_ANSWER` would be untrue.
  - A peer that can't be read three times in a row is no longer waited for, until the next `bluetooth_set_paired`. Why: it would connect and disconnect for ever.
- **2026-12-27, How the driver `c6` is built (5.8.2).** (Claude's, where the plan didn't work or didn't say.)
  - Its value is `link`, not `state`: every part already has a `state`, and a second one is a kernel crash. The same holds for the values in the plans of `bt` (5.8.3) and `wifi` (5.10.4).
  - `console_write`, `console_read` and `mem_free` get another name for the linker, on the Nano only (`platform/nano/kernel.cmake`). Why: IDF's `vfs`, which `esp_hosted` needs, has functions with the first two names, and lwIP one with the third, so 5.10.2 would have met it too. Rejected: turning `vfs` off, since IDF then puts lwIP's sockets in its place.
  - `esp_hosted`'s own Wi-Fi (`CONFIG_ESP_HOSTED_HOST_FEAT_WIFI`) was off until `wifi` (5.10.4) turned it on.
- **2026-12-28, How the driver `bt` is built (5.8.3).** (Claude's.)
  - Its value is `radio`, for the same reason as `link` in `c6`.
  - In a peer's average, only signals heard in pairing mode count, and none from before a silence of more than a second. Why: they may be from another place.
  - NimBLE's thread is started with `esp_nimble_enable`. Why: `nimble_port_freertos_init` crashes the kernel when there is no memory.
- **2026-12-31, How `bt` pairs, and how peers come back (5.8.4).** (Claude's.)
  - NimBLE's types stay in `bt-nimble.c` and `bt-link.c`. Why: the rest is tested on the PC, with an invented radio.
  - Of the saved keys only the peer's long-term key is needed; our half may be empty. Why: we begin the encryption, always with the peer's key, and the RK302 asks for none of ours. Before, its keys were refused as damaged.
  - The signal of connected peers is read every 10 s. Pairing listens a tenth of the time, as searching does.
  - A failed pairing is reported only when nothing of it is left. Why: the next one can begin at once.
  - To pair a ninth peer, NimBLE drops the keys of one that is away, and gets them back afterwards. Why: it has room for 8.
- **2026-12-27, Network and Wi-Fi on the Nano (5.10).** (Andre; the smaller ones are Claude's picks that he approved.)
  - The driver `network` uses lwIP's own callbacks. Why: they are almost exactly our events, with no extra threads and one copy of the data less. Rejected: socket calls, to share code with the emulator: lwIP has no `epoll`, and the waiting, names and ping, the harder half, would have to be rewritten on both sides. What is shared is the tests.
  - Ethernet takes GPIO 35 only while a cable is in, so BOOT opens kshell whenever there is none. Why: Wi-Fi is used most of the time. The cost: the pin changes hands at each plugging, which is untried. Rejected: Ethernet always on, where BOOT never works; a setting to turn Ethernet on, one more call and one more step for the user.
  - Wi-Fi comes before Ethernet. Why: it needs nobody at the board.
  - What concerns the C6 itself (the start doesn't wait for it, wrong firmware, a link that can't be stopped) is as in "Bluetooth keyboard and mouse (5.8)": 5.8.2 builds the driver `c6`, for both. (5.10.1, a trial of the same, was dropped for that.)
  - Losing the Wi-Fi or the cable breaks its connections at once. Why: lwIP does so when the address goes, and the emulator does too.
  - With a cable plugged in while on Wi-Fi, open connections stay on Wi-Fi and new ones use Ethernet.
  - Open networks, or WPA2 and newer; WEP and WPA are refused.
  - 32 connections, as in the emulator, and 4 name searches at once, lwIP's default. No names of addresses (`find_name`): lwIP can't do it.
  - The tests use the network of `bringup/wifi/network.txt`, which goes only into the tests; without the file they are skipped.
  - The speed is only reported. Why: `make wifi` itself is now below its limit, for an unknown reason (OPEN_QUESTIONS).
- **2026-12-30, How the Nano's `network` is built (5.10.2).** (Claude's.)
  - lwIP's data is in the PSRAM (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`). Why: one full connection holds 105 KB, and `c6` crashes the kernel when the internal RAM runs out. The start takes 10 KB of it (396,795 bytes free before, 386,819 after).
  - lwIP's IPv6 and DHCP server are left out of the build. Why: nothing uses them, and the partition stays at 2 MB. The OS's program takes 1,451,808 bytes of its 2 MB; at 215b68e, that morning, it took 1,256,320, but other changes since are in that difference too.
  - A new `tcp_pcb` is made between lwIP's lock and ours. Why: to have room for it, lwIP may break another connection, whose callback takes ours.
  - A closed connection that lwIP keeps for 2 minutes is let go at once. Why: lwIP then frees it without a callback.
  - UDP answers `ERROR_NO_MEMORY` when lwIP has none for a message.
  - lwIP's thread keeps its 3 KB of stack: with `/net` in use, 2.5 KB were never used.
- **2026-12-30, Names, ping and interfaces of the Nano's `network` (5.10.3).** (Claude's.)
  - All pings share one `raw_pcb`. Why: lwIP still uses it after its callback, so a ping that ends there can't free its own.
  - The changes of the interfaces come from IDF's `IP_EVENT_NETIF_UP` and `_DOWN`. Why: they are sent when the state is already the new one. Rejected: the events of Wi-Fi and Ethernet, whose parts of IDF aren't in the build yet.
  - Searches and changes of addresses are done in lwIP's thread. Why: their events must not come in the caller's, and breaking a connection takes `network_lock`. So `network_set_interface` returns before the change is applied.
  - The driver puts back the name servers after each change. Why: IDF forgets those in use when any interface changes its addresses.
  - From fixed to automatic, the address is taken away first. Why: IDF does it without telling lwIP, whose connections would stay.
  - What `test/nano/interfaces.c` needs of IDF is kept in the kernel. Why: it shares variables with what is there, so the test can't have its own.
- **2026-12-31, How the Nano's `wifi` is built (5.10.4).** (Claude's.)
  - The thread `wifi` makes all requests to the C6 but the one for the signal. Why: each may wait 5 s for a silent C6, and the module's calls mustn't.
  - The C6's storage is set with `eh_host_wifi_set_storage`. Why: in `esp_hosted` 3.1.0 `esp_wifi_set_storage` does nothing, and the C6 would keep the passwords in its flash.
  - Joining another network while in one calls `esp_wifi_connect` a second time. Why: the end of the old network comes late, and `esp_hosted` takes it for the end of the new attempt, which goes on in the C6.
  - IDF's events are followed one by one. Why: a handler of all of them runs before IDF's own, which move the interface.
  - A join is given up after 29 s. Why: the module was promised an answer in 30.
  - `nvs_flash_init` isn't needed.
  - Measured: the C6 and `wifi` take 94.7 KB of internal RAM, which leaves 262 KB in the test; joining takes none, and three restarts of `c6` lose none. Joined in 2.9 s, an address in 3.9. The OS's program takes 1,700,576 bytes of its 2 MB.
- **2026-12-31, How the network's speed is measured (5.10.5).** (Claude's.)
  - By hand, with a mark of its own, `by-hand`. Why: it takes a minute and checks no speed, and without a mark the board's build would leave it out.
  - One thread in the test does everything, woken by each event. Why: the calls never wait, so a second thread would only add a lock.
- **2027-01-01, Packets that arrived over Wi-Fi are copied to the PSRAM (`CONFIG_LWIP_L2_TO_L3_COPY`).** (Andre.) Why: `esp_hosted` leaves each in the internal RAM until the program reads it, 69 KB for a full connection, and with three the C6 fell silent and the network was gone. Now three take nothing. The cost: one more copy, which three runs each way didn't show in the speed (numbers in `reports/5.10.5.md`). Ethernet wasn't looked into.
- **2027-01-01, The computer's name on the Nano (7.15.10).** (Claude's.)
  - At most 32 letters, and a longer one is `ERROR_BAD_REQUEST`. Why: it is IDF's limit for a hostname, and a name that is cut would be another one.
  - Each interface gets it in `network_interface_set`. Why: it must be there before the first question for an address.
- **2026-12-27, How the Nano's disk driver is built (5.6).** (Claude's.)
  - The SDMMC controller, shared with the C6, is never deleted: the linker replaces `sd_host_del_controller`. Why: closing the card's slot for a new card could delete it while `c6` adds its own. Rejected: a lock in both drivers, which `c6` can't hold around the library's stop, since that may never end.
  - A card that stops answering is switched off and on before it is told apart from a removed one, so a stuck card comes back with a restart of the driver.
  - The crash calls use the controller's DMA, polled. Why: on this chip, reading the FIFO with the CPU takes nothing out of it.
  - (11.1.2.2) The crash describe and the normal one write the maker, name and serial number with the same function, `sd_fill_info`. Why: `format` compares them, and another text would make the same card look like a different one. The crash size is calculated in 64 bits. Why: IDF's macro overflows at 2 TB.

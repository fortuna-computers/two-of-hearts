# bluetooth

`/dev/bluetooth`: searching for Bluetooth keyboards and mice, pairing them, and remembering them. Tasks 7.16.1 (paired, settings), 7.16.2 (searching and pairing), 7.16.3 (the start without a keyboard), 7.16.4 (kshell), 7.16.5 (tried on the Nano), 14.13 (the message on the screen).

Decided before: DECISIONS "Bluetooth pairing: `/dev/bluetooth`", "No keyboard at start: the kernel searches by itself", "A keyboard that can't type the number must be close", "Wi-Fi and Bluetooth control". The driver: `drivers.md` "Bluetooth keyboard and mouse (5.8)".

## Code map

Behavior: `doc/internals/bluetooth.md`.

- `kernel/bluetooth/bluetooth.c`: the driver's events, the thread, the settings, the folder `/dev/bluetooth`, the part.
- `kernel/bluetooth/nearby.h`, `nearby.c`: the search, what it found, the database `nearby`. `CLOSE_SIGNAL`.
- `kernel/bluetooth/pairing.h`, `pairing.c`: the pairing that is running.
- `kernel/bluetooth/first-keyboard.h`, `first-keyboard.c`: the start without a keyboard, its messages, the database `first_keyboard`. `kernel/bluetooth.h`: the messages, for the rest of the kernel.
- `kernel/bluetooth/paired.h`, `paired.c`: the list with the states of its entries, its bytes in the NVRAM, the database `paired`.
- `kernel/bluetooth/peer.h`, `peer.c`: addresses as keys, and the names, for both lists.
- `kernel/bluetooth/internal.h`: the lock, waking the thread, and what the others ask of `bluetooth.c`.
- `kernel/devices/bluetooth.h`: the driver's interface. `platform/pc/bt.c`, `platform/nano/bt.c`: the drivers.
- Tests: `test/kernel/bluetooth-paired.c` and `bluetooth-pairing.c` and `bluetooth-first.c` (fake radio and NVRAM, in `bluetooth-radio.h`; fake keyboard, in `bluetooth-keyboard.h`), `test/pc/bluetooth.c` (the emulator's peers, with restarts), `test/pc/bt.c` (the emulator's driver), `test/user/bluetooth.py`.

## Decisions

- **2026-12-28, The entry in `paired` shows its own progress (7.16).** (Andre.) Adding it returns at once; then its `state` changes, with the `number` to type and at the end the reason of a failure. The program subscribes to it. Why: nothing new to learn, it is a database as any other. The cost: a failed entry stays until it is removed or the computer restarts; it is never saved. Rejected: a third database, `pairing`, with the entry in `paired` only after it worked.
- **2026-12-28, `bluetooth` publishes the message of the start, and draws nothing (7.16).** (Andre.) In `/dev/bluetooth/first_keyboard` and in the log. Drawing it on the screen waits for the module `screen` (14.9), as 14.13. Why: the screen will belong to that module. Rejected: `bluetooth` drawing with kshell's font, partly thrown away later, and a kernel module that depends on kshell. (Since 2027-01-02 the terminal draws it, and not the module `screen`: `modules/apps/terminal.md`, 14.13.)
- **2026-12-28, Kshell pairs too (7.16).** (Andre.) A command of its own, `pair`, since the answer of `do` comes only at the end and the number must show in the middle. Opened without any keyboard, as with BOOT, kshell shows the search and the number, and gives the prompt when the keyboard connects. Why: the first keyboard can be paired on the computer's own screen before the module `screen` exists. Rejected: kshell opening as always, which without a PC or USB keyboard is a dead end.
- **2026-12-28, With a keyboard already paired, the search at the start waits 10 s (7.16).** (Andre.) Until then only a key on the paired one is asked for; after that also a new one is searched for, and whichever comes first ends it. With none paired, 3 s. Why: a sleeping keyboard comes back only with a key, and it may be broken or lost. The cost: after 10 s a stranger's keyboard held very close could pair. Rejected: never searching when one is paired.
- **2026-12-28, The small choices of `bluetooth` (7.16).** (Claude's picks, Andre agreed.)
  - The keys of `nearby` and `paired` are addresses, `C4:12:F5:0A:33:01`. Only what is in `nearby` can be paired.
  - `nearby` searches in rounds of 30 s while it is open. What is silent for 10 s leaves it. Why: the RK302 changes its address in pairing mode.
  - Closeness counts in every pairing, also in kshell and in programs, and for mice, which can't type a number. "Close" is -60 dBm, provisional, on the average of one second, which the driver works out.
  - Settings: `on` (yes) and `pair_without_number` (no), which drops that rule.
  - The search at the start respects `on = false`. A USB keyboard or the PC is then needed.
  - The search at the start takes only keyboards, the strongest first. It ends when any keyboard connects, USB too, and doesn't begin again by itself if one is lost later.
  - A mouse with extra keys counts as a keyboard. If it stops the search, `pair` from the PC is the way out.
  - All pairings are one value in the NVRAM, written only when the list changes.
  - With 8 paired, `pair` and programs get an error. The search at the start forgets the oldest that isn't connected. Why: otherwise there would be no keyboard at all.
  - Kshell: `pair`, `pair list`, `pair forget NAME`; Esc gives up.
- **2026-12-28, From the plans of `bluetooth` (7.16).** (Claude's picks. Andre agreed to the first two, which are interfaces; the others were told to him, not discussed.)
  - The driver tells when a paired peer connects and disconnects, with a new event, `bluetooth_connected_event`. Why: `paired` shows it, and the oldest that isn't connected must be known; the keyboard's own device has no address.
  - The NVRAM has one user in the kernel, `kernel/stored.h`, which `settings` and `bluetooth` call. Why: a device type can have only one module, and both need it.
  - An entry keeps the address that it was added with, also after a restart, though the peer's permanent one may differ. Why: the program that added it follows that key.
  - Opening kshell without a keyboard begins the search again, if it had ended. Why: a keyboard lost later would otherwise leave BOOT useless.
- **2026-12-30, How the module treats its driver and the NVRAM (7.16.1).** (Claude's picks.)
  - `/dev/bluetooth` stays during a restart of the driver, also if that fails, and goes only with the device. Why: what is paired and the settings don't need the radio, and a program's subscription survives. Rejected: removing it at each restart, as the plan could be read.
  - It appears only after the settings and the list were read. Why: nobody finds the list empty by mistake.
  - The value in the NVRAM is read before each write, which doesn't happen if it is equal or can't be read. Why: a write may disturb the picture, and an old list isn't lost.
  - The signal isn't kept. Why: it means nothing later, and would make equal lists differ.
  - A driver that doesn't take the list still gets the radio turned on. Why: searching works without it.
  - The thread has a flag for "something changed", besides the wake. Why: what it calls also sleeps (`resolver_remove`, `driver_retry`) and takes the wake; ThreadSanitizer's run lost one.
- **2026-12-30, How searching and pairing are built (7.16.2).** (Claude's picks.)
  - Adding with the radio off, or one that is connected, is `ERROR_BAD_REQUEST` also if it isn't in `nearby`. Why: it never is then, and "not found" would hide the reason.
  - Changing a value inside an entry stays `ERROR_NOT_SUPPORTED`; what isn't an address is `ERROR_BAD_REQUEST`.
  - A number is required or not as the peer was when it was added, not when the driver begins. Why: that is when it was held close.
  - The driver gets the list again after every pairing, also a failed one. Why: it then disconnects one that was paired after it was given up, and has the earlier pairing of one that was tried again.
  - Pairing again puts the entry last. Why: the start without a keyboard forgets the oldest.
  - If the old list could only be read after the start, the first save puts it in front of the new one. Why: a passing fault of the NVRAM would otherwise lose the pairings.
  - The part shows `state` for each of `paired`, not `connected`. Why: the list also has those that are being paired, or failed.
- **2026-12-30, How the start without a keyboard is built (7.16.3).** (Claude's picks.)
  - A program's pairing ends the start's, which is tried again later. Why: the plan says that the program's goes first, and a neighbor's keyboard could otherwise hold it back for a minute.
  - A keyboard that appears during the start's pairing ends it after 500 ms, and not if the driver said that the new one connected. Why: the keyboard's device has no address to tell them apart, and may come a little before the driver's event.
  - After a pairing that worked, 10 s pass before another keyboard is tried. Why: its device may come later, and a second one would be paired meanwhile.
  - With 8 paired, if all connect while the new one pairs, the oldest goes anyway. Why: the list holds 8, and without the new one there is no keyboard.
  - The number of the start's pairing is in the log. Why: the log is one of the two places that say what to do. For programs' pairings it still isn't.
  - Setting `state` to `search` forgets what failed before. Why: the user asked for a new search.
- **2026-12-30, How kshell's `pair` and its opening without a keyboard are built (7.16.4).** (Claude's picks.)
  - A failed entry is removed only if it wasn't in `paired` before. Why: a failed try would otherwise lose an earlier pairing, which the module keeps on purpose. The plan removed it always.
  - Esc in the middle of a pairing removes the entry, also of a device paired before, and says so. Why: removing it is the only way to give a pairing up.
  - The opening begins the search again only after a second without a key. Why: a script opens kshell too, and mustn't start a search that could pair with somebody's keyboard.
  - A change of the signal alone brings no new list. Why: on real hardware it changes all the time.
  - Numbers go up to 99, at most 20 devices show, and after 99 a new one takes the number of one that is gone. Why: two digits are quick to type.

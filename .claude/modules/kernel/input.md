# input

`/dev/keyboard` and `/dev/mouse`: joins all keyboards and mice, and turns what the drivers send into short texts. Tasks 7.12.1 (layouts), 7.12.2 (keyboard), 7.12.3 (mouse), 7.12.4 (settings), 7.12.5 (kshell uses the layouts).

The form of the messages: DECISIONS "`/dev/keyboard` delivers key events as short text", "`/dev/mouse` delivers one short text message per event", "The mouse can also give a position", and the decisions below. What the drivers send: DECISIONS "Keyboard and mouse drivers send raw events".

## Code map

In `kernel/input/`; how it behaves is in `doc/internals/input.md`.

- `key.h`, `key.c`: a key's number to its name and character, with dead keys.
- `layout.h`, `layout.c`: finding a layout, and looking up its tables.
- `input.h`, `input.c`: the module: the drivers' events, the thread `input`, the lights, the part.
- `keyboard.h`, `keyboard.c`: held keys, locks, dead keys and repeats, to messages.
- `mouse.h`, `mouse.c`: the speed, the wheel and the held buttons, to messages.
- `events.h`, `events.c`: the streams, one for each kind: the stream with one reader and those who write: the queue, losing, the folder.
- `message.h`, `message.c`: the texts of both, made and checked.
- `input-settings.h`, `settings.c`: the settings, their two databases, and what is kept of them.
- `layouts/`: the nine tables and `compose.c` (dead keys), copied from the graphics card, not to be edited; `layouts.c`, their list, is ours.
- Tests: `test/kernel/input-layouts.c`, only in the emulator; `test/kernel/input-keyboard.c` and `input-mouse.c`, on both; `test/kernel/input-settings.c`, on both, with a card in memory; `test/pc/restart.c`, the layout after a restart; `test/pc/input-stream.c`, the emulator's keyboard and mouse with the whole kernel.

## Decisions

- **2026-12-28, Only one program reads the keyboard (7.12).** (Andre.) Probably the WM. A second reader gets an error, "in use"; the mouse follows the same rule. Opening only to write, as the PC does in tests, is always allowed, and gives nothing to read. Why: two readers would each get some of the keys, or act twice on one key. Rejected: the last one to open takes the keys (Claude's pick); all readers get all; each key to any one of them.
- **2026-12-28, Settings of the keyboard and mouse as those of any device (7.12).** (Andre.) At the start `input` reads them from `/settings/system`; while the computer runs they are changed in `/dev/keyboard/settings` and `/dev/mouse/settings`, and `input` applies and saves them. So both devices are folders, and `/dev/mouse` too has settings, its `speed`. It follows DECISIONS "A module reads and saves its own settings". Rejected: only in `/settings/system`, as the time zone (Claude's pick).
- **2026-12-28, A repeat has a sign of its own, `*` (7.12).** (Andre.) Holding A gives `A+ a`, `A* a`, `A* a`, `A- a`. Why: a text program takes `*` as `+`, a game ignores it, and neither remembers which keys are down. Rejected: another `+`; no repeats, with a timer in each reader.
- **2026-12-28, The layouts of the Fortuna Graphics Card (7.12).** (Andre: the same as on Ace, which had them from the card.) US, US International, ABNT2, UK, German, French, Spanish, Italian, Portuguese, with dead keys. Its tables are copied, not made again: they come from Linux's layouts by its tool `xkb-convert`, which stays there. Why: already in use on the card, and nothing new to install here.
- **2026-12-28, The small choices of `input` (7.12).** (Claude's picks, Andre agreed.)
  - The streams are `/dev/keyboard/events` and `/dev/mouse/events`.
  - With nobody reading, events are dropped. Why: a new reader mustn't get old keys.
  - A reader that falls behind: movements of the mouse join into one. If something is lost, the reader is told, and all that was held counts as released. Why: a lost release would hold a key for ever.
  - A key's name follows the layout: the one that types `q` is `Q`, also on a French keyboard. Why: shortcuts go by what is printed on the key. The cost: the WASD of a game is in other places there.
  - A code ends at the sign, so it can have three letters (`F10+`). The number pad has its own codes (`K5`).
  - `w` is the Windows key held. The right Alt isn't `a` in layouts that have a third character on it.
  - No character with Ctrl or Alt held. A release repeats the character of its press.
  - Repeats after 500 ms, 30 per second, only of the last key pressed.
  - What is written to `events` goes to the reader as it is, without the layout. Why: a test can type any character with any layout.
  - The mouse's `speed` is a percentage, 100 at first. It doesn't change positions (`@`).
  - Num Lock is on at the start.
  - Kshell uses the same tables and the chosen layout.
  - Media keys are a task of their own (7.28, postponed: "No media keys for now"), since the drivers change too.
- **2026-12-28, Smaller ones, from the plans (7.12).** (Claude's picks, not discussed.)
  - With Num Lock off, or Shift held, a key of the pad has the name of what it then does (`UP`, not `K8`). Why: otherwise each reader would have to know it.
  - What is held, in a message, is what is held after it: pressing the left Shift is `LS+s`, releasing it `LS-`.
  - A key held on two keyboards gives two presses and two releases. Why: nothing to count, and nobody does it.
  - A repeat isn't sent while another message waits. Why: a slow reader would go on writing after the key was released.
- **2026-12-28, No media keys for now (7.28).** (Andre.) Volume, play and the like do nothing, on USB and Bluetooth keyboards and in the emulator: the drivers ignore those of the consumer page (0x0C), and `input` those that the keyboard page has (127 to 129), which have no name. It came up when planning USB, where they are usually in a second interface of the keyboard, which `usb` doesn't open. If the task is taken up again:
  - Agreed before it was postponed: only seven keys get a name (volume up and down, mute, play/pause, stop, next, previous); the drivers send them with the same `keyboard_key_event`, as 0xC000 plus their number in USB's consumer page, so volume up is 0xC0E9.
  - Not settled: whether on USB the second interface joins the keyboard of the same device (Claude's pick) or is a keyboard of its own; the names of the keys.
  - Known: the RK302 has them in a report of its own (`design.md` "Radio"), never tried by pressing them.
- **2026-12-30, How the layouts are kept (7.12.1).** (Claude's, low-level.)
  - A layout has its names inside, not pointers, and `layout_at` is a function, not a table. Why: constant tables with pointers count in the budget of `make test-small`, which is full; so they add nothing.
  - `layout_char` takes the key as 16 bits, as the drivers send it. Why: with 8, as on the card, key 260 would be key 4.
- **2026-12-30, Small choices of `/dev/keyboard/events` (7.12.2).** (Claude's, not discussed.)
  - A message that doesn't fit is lost with the others, also a press. Why: one rule, and all that is held counts as released anyway.
  - A reader never gets the release of a key that it didn't see pressed, also when somebody wrote the press. A release of what they never pressed goes as it is.
  - The releases after a loss, or when who writes closes, don't say what is still held. Why: to the reader, all of it is released.
  - If the queue is full when the last who writes closes, that counts as a loss. Why: a close can't wait.
  - Rounds, one for each open and each loss, in place of a mark in each held key: the thread and the reader's open would race to change the marks.
- **2026-12-30, Small choices of `/dev/mouse/events` (7.12.3).** (Claude's, not discussed.)
  - Keyboards and mice have a queue each between the interrupts and the thread. Why: a mouse that sends too much mustn't make the keyboard lose keys.
  - With the queue full, a movement that joins the last message is still accepted. Why: it needs no room.
  - A movement beyond 32767 after the speed becomes several messages. Why: cutting it would lose part of it.
  - What is left of the speed's division is one for all mice. Why: it is less than one step, and one is simpler.
  - `1+` to `3+` are refused when written. Why: those buttons have their letters, and one name for each is enough.
- **2026-12-30, Small choices of the settings (7.12.4).** (Claude's, not discussed; the errors are from the plan.)
  - A number out of range in the file is brought to its limit, without a line in the log. What can't be used, an unknown layout or another type, is logged and the default counts. Why: `audio` does the same, and DECISIONS says that a value out of range is brought back.
  - The value is handed to `settings` with the module's lock held. Why: the last change is then also the last one saved. The save itself comes later, in another thread, without that lock.
  - The repeats and the speed can't be changed after a kernel crash. Why: a change is saved and told now, so it needs a function, which a crash doesn't run; and nothing used them then.

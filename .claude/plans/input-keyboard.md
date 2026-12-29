# `/dev/keyboard` (7.12b)

Goal: the module `input`, with `/dev/keyboard/events`: all keyboards as one stream of short texts, also written by the PC. After 7.12a. It needs nothing of `process`: the tests use the kernel's calls (`kernel/stream.h`).

Decisions: `modules/kernel/input.md`. Read `doc/internals/stream.md` "Writing a module with a stream", and `kshell/keyboard.c`, which already does much of this for kshell.

## The message

`KEY SIGN HELD [space CHARACTER]`, without a newline: `A+ a`, `A+s A`, `A* a`, `DL+ca`, `SP+  `, `++ +`.

- SIGN: `+`, `-` or `*`. The first byte is always of the name, so the sign is the first of the three from the second byte on.
- HELD: of `s`, `c`, `a`, `w`, in this order, what is held after the event.
- At most 16 bytes.

`kernel/input/message.h`, `message.c`: makes one, and checks one that was written (`ERROR_BAD_REQUEST`): a name of one UTF-8 character or one that `key_name` can give, a sign, HELD in any order without repeats, and at most one character, not a control one. 7.12c adds the mouse's.

## Files

- `kernel/input/input.c`: `MODULE(input_init)`, the part `input`, the thread, both devices' queues from the drivers.
- `kernel/input/events.h`, `events.c`: a stream with one reader, for the keyboard and, in 7.12c, the mouse: its two resources, the queue of messages, losing, what a writer holds.
- `kernel/input/keyboard.h`, `keyboard.c`: from key numbers to messages: held keys, locks, dead keys, repeats. Its own functions take the time as an argument, so that they are tested without waiting, as `keyboard_parse_time` in kshell.

## The events (`events.c`)

- **Two resources**, since a module can't tell who calls `read`: `reader`, with `read`, given when `how` has no `OPEN_WRITE`; and `writer`, with only `write`, given with it. So the PC and a reader never share one. `open` gives `ERROR_IN_USE` for a second reader; `reader`'s `close` frees it. The resolver runs `open` and `close` of one `Place` one at a time (`kernel/resolver/places.c`, `turn`), so a flag under the module's lock is enough.
- `ERROR_IN_USE` is new, at the end of `kernel/error.h`: "in use by another program".
- `do resolver find` and `do resolver read` open to read, so they too are refused while somebody reads. Say it in `doc/`.
- **Without a reader** messages are dropped, and a write is `OK`. At `open` the queue is empty.
- **The queue**: 64 messages. `read` gives one, `ERROR_NOTHING_NOW` without any, `ERROR_STREAM_MESSAGE_TOO_LONG` as in `stream.md`. New message: `resolver_ready(&reader)`.
- **Full, from a device**: the queue is emptied; the next `read` is `ERROR_STREAM_LOST`, once; after it come the releases of all that the reader was told is held. The later real releases say nothing. The part counts it, and one line goes to the log each time.
- **Full, from a writer**: `ERROR_NOTHING_NOW`, so the writer waits; each `read` that frees room, and the reader's `close`, call `resolver_ready(&writer)`.
- **What a writer holds**: a list of the names it pressed and didn't release, with their characters, at most 16; when the last writer closes, their releases are sent. A seventeenth press: `ERROR_BAD_REQUEST`.

## The keyboard (`keyboard.c`)

- **Drivers' events may come in interrupts**: `key_event` puts keyboard, key and whether it was pressed in a queue of 64 under an `IrqLock`, and wakes the thread `input` (`PRIORITY_HIGH`, created in `input_init`; stack 4 KB, in `platform_limits.h` if 7.27a is done). Everything else is done by the thread. This queue full: all held keys count as released, as in `kshell/keyboard.c`.
- **Held keys**: at most 32, each with its keyboard, number, the name and character of its press, and `told`: the reader got the press. A release sends that name and character, and only if `told`. So a new reader never gets the release of a key it didn't see pressed, but a Shift that was already held counts.
- A press of a key already held, a release of one that isn't, and a key without a name are ignored.
- **All keyboards together** decide what is held and the locks. What is written by the PC doesn't count there.
- **Locks**: Caps, Num and Scroll Lock change at each press. Num Lock on at the start. After a change, and when a keyboard is added, the thread sets the lights of all with `keyboard_set_lights`, with the device held as in kshell's `begin_keyboard`; errors are ignored. No lock of the module is held during the call.
- **A keyboard that goes away**, also when kshell borrows it: what it held is released, with messages. The locks stay.
- **Repeats**: the last key pressed, unless it is a modifier, a lock or a dead key. They stop when it is released, or when any other key is pressed or a modifier released. The thread sleeps until the next one. One that is late isn't made up for. None while the queue has a message.
- The layout is a pointer, `input_layout()`, atomic, for 7.12e too. A change drops a waiting dead key.

## The part `input`

Values: `layout` (text, can be changed), `repeat_delay` (ms, 100 to 2000), `repeat_rate` (per second, 0 to 60; 0: none), all changeable, only until a restart; 7.12d saves them through the same functions. Read-only: `keyboards`, how many; `lost`, how many times; `keyboard_in_use`.

## Other tests that use the keyboard

The OS now has a module for the type "keyboard", so whoever registers another and starts the whole kernel crashes ("already has a module"). Check `test/pc/kshell-screen.c:449`, `kshell-crash.c:700`, `test/pc/input-events.h`, `test/kernel/borrow.c`, `devices.c`, `drivers.c`. Most never call `modules_init`, and stay as they are.

## Tests

`test/kernel/input-keyboard.c`, `fresh`, both platforms, with a fake driver as in `borrow.c`:

- Every message of this plan; two keyboards, Shift on one and a letter on the other; Shift released before the letter; more than 32 held.
- One reader: the second `ERROR_IN_USE`, works after the close; a writer that reads: `ERROR_NOT_SUPPORTED`; the folder has `events`; `/dev/keyboard/x`.
- No reader: nothing is kept; a key held during the open gives no release; a held Shift counts.
- Losing: 65 presses, the error once, then the releases, then new keys as always. A writer waits for room, and one with limit 0 gets `ERROR_TIME_LIMIT`.
- The PC's writes: `A+ é` with the US layout, bad ones (`""`, `A`, `+`, `A+x`, `ZZ+`, `A+ ab`, half a UTF-8 character, 17 bytes), a close with keys held.
- A keyboard that leaves with keys held; `devices_borrow` and back; the lights after each lock, for a new keyboard, and for one without lights.
- Repeats, with given times: start, rate, each reason to stop, rate 0, a slow reader.
- Threads: a device that sends, a writer, and a reader that opens and closes, 1,000 rounds; also in `make test-threads`.

`test/pc/input.c` or a new one: `input_key` of the emulator to the stream, with the whole kernel.

`make test-all`.

## Documents

`doc/internals/input.md`: the stream, for who reads and who writes, with an example of each. `doc/user/kshell.md`: `set input.layout br`. `resolver.md`: the example `do resolver read /dev/keyboard` becomes `/dev/keyboard/events`, and is real; the table of what is registered. `stream.md`: this is the first stream of the OS, if it still is. The errors' table. `img/internals.svg` and `.png` if the paths there change. The Code map.

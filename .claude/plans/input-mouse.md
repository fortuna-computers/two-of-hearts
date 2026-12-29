# `/dev/mouse` (7.12c)

Goal: `/dev/mouse/events`, all mice as one stream, also written by the PC. After 7.12b, whose `events.c` it uses.

Decisions: `modules/kernel/input.md`.

## Messages

| Message | |
|---|---|
| `12 -3` | moved since the last one; right and down are positive |
| `@412 230` | the pointer is now there; only the PC writes it |
| `l+` `l-`, `m`, `r` | a button; from the fourth on, its number: `4+` |
| `w+` `w-` | the wheel, one step, up or down |

A written one is checked: whole numbers from -32767 to 32767, not negative after `@`, buttons to 32, nothing else before, between or after. `0 0` is accepted. Otherwise `ERROR_BAD_REQUEST`.

## How

- `kernel/input/mouse.h`, `mouse.c`; `message.c` makes and checks the texts.
- **Joining**: a movement is added to the last message of the queue if that is a movement too, from a device or a writer; an `@` takes the place of an `@` that is last. So the queue keeps numbers, and the text is made at the `read`. If the sum passes 32767, a new message. The same in the queue of the interrupts, for one mouse: a mouse may send 1,000 movements per second.
- **Speed**, a percentage from 10 to 1000: each movement of a device times `speed` / 100, and what is left of the division is kept for the next, for each axis. A result of 0 0 sends nothing. Written movements aren't changed.
- **Wheel**: one message for each step, at most 8 for one event of a driver.
- **Buttons**: held ones with `told`, as the keys. A mouse that goes away releases its own. Losing is as in `events.c`.
- The part `input` gets `speed`, changeable, and the read-only `mice` and `mouse_in_use`.

## Tests

`test/kernel/input-mouse.c`, `fresh`, both platforms:

- Each message, from a device and written; the bad ones (`12`, `12 `, `1 2 3`, `@-1 2`, `x+`, `33+`, `l`, `w*`, 40000).
- Joining: 1,000 movements without a read are one, with the right sum; a click between two keeps the order; the limit of the sum.
- Speed 50 with movements of 1, both directions; 300; 10.
- A wheel of 100 steps. Two mice. One that leaves with a button held. Clicks until something is lost.
- A second reader; no reader; the writer that closes with a button held.
- The keyboard isn't affected by a mouse that loses.
- `make test-threads`.

In the emulator with the whole kernel: `input_mouse_move` and the others reach the stream.

`make test-all`.

## Documents

`doc/internals/input.md`, the resolver's table of what is registered, the Code map.

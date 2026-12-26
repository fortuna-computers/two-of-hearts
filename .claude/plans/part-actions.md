# 4.1c Actions, and the first real tables

**Goal:** a part lists actions that can be run by name; the emulator's `sound`, `sd` and `network` get tables. After 4.1b.

**Decisions:** DECISIONS "Parts: one table for kshell and for programs (4.1)", "Drivers and modules offer named actions to kshell".

## Interface

In `part.h`:

```c
struct Action {
    const char *name; /* NULL ends the table */
    const Value *arguments; /* rows with name, type, min, max, names, help; NULL: none */
    const char *help;
    Error (*run)(Part *, const ValueData *arguments, char *answer, size_t size);
    bool after_crash; /* it takes no lock and trusts nothing */
};
```

- `Part` gets `const Action *actions`.
- `answer` is an optional line of text; it is empty when `run` is called.
- Go through a part's actions, own first, then the free ones; find one by name; run one from its arguments as text. All arguments are needed: a wrong number of them, or one that doesn't parse or is outside its limits, is `ERROR_BAD_REQUEST`, and `answer` says which and why. `run` isn't called then.
- `run` is called without the part's lock, possibly by several threads at once and while programs run. For a driver's own actions, `driver_begin` and `driver_end` go around it (not for the free ones). It ends within a known time, as every driver call.
- After `parts_crashed()`, an action without `after_crash` is `ERROR_NOT_SUPPORTED`.
- Free action, for drivers: `restart`, which calls `driver_restart`, also on a failed driver. As that function, never from the thread "drivers".
- Kernel crashes at registration: two actions with one name, one with the name of a free one, a `run` that is NULL, an argument of type list.

## The first tables

| Driver | Rows |
|---|---|
| `sound` (`platform/pc/sound.c`, `sound_lock`) | `volume`, 0 to 100, changed by a function that calls `set_volume`; `playing`; `gaps`, a new counter raised in `begin_gap`, `normal_max` 100 |
| `sd` (`platform/pc/disk.c`, `card_lock`) | `sectors` (0 without a card), `read_only` |
| `network` (`platform/pc/network.c`, `network_lock`) | the list `connections`: `number`, `kind` (tcp, server, udp, ping), `port` (`asked_port`; 0: chosen by Linux), `connecting`, `failed` |

A changed volume lasts until the driver restarts, and the module isn't told. No `tone` action: the driver only plays pieces that a module gives it, so `do audio tone` comes with the module `audio` (7.14).

`gaps` starts again with the driver (`start` sets it to 0).

## Steps
1. Actions in `part.h` and `part.c`, with `restart`.
2. The three tables.
3. Code map of `modules/kernel/parts.md`.

## Tests
- `test/kernel/part-actions.c`, also on the board: a fake part. Arguments of several types; too few, too many, each wrong; the answer; an action that fails; `restart` on a working and on a failed fake driver, with the counts; an own action on a stopped driver is `ERROR_GONE`; two threads running one action.
- After `parts_crashed()`, in the test that 4.1b made for it: both kinds of actions.
- `test/pc/sound.c`: change the volume through the table and see it in the WAV file; one above 100 is refused; the gaps count. `test/pc/disk.c`: `sectors` with the card in and out. `test/pc/network.c`: the list with a server and a connection, and after closing them.
- `misuse.c`: each crash above.
- `make test`, `make test-threads`, `make test-memory`.

## Documentation
`doc/internals/parts.md`: actions. `emulator.md`: the values of the three drivers.

## Open
Nothing.

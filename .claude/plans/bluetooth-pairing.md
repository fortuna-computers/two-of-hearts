# `/dev/bluetooth`: searching and pairing (7.16b)

Goal: `nearby` finds, and adding an entry to `paired` pairs. After 7.16a and 7.12b (`ERROR_IN_USE`). In the emulator.

Decisions: `modules/kernel/bluetooth.md`.

## Searching (`kernel/bluetooth/nearby.h`, `nearby.c`)

- `/dev/bluetooth/nearby` is one resource. Its first `open` begins the search and its `close` ends it: the resolver calls them for the first and the last user. A subscription counts as open.
- While somebody wants it, or 7.16c does, the thread calls `bluetooth_search(d, 30)`, and again at each `search_ended_event`. When nobody does, `bluetooth_stop_search`. With the radio off it waits: the database is empty, without an error.
- **Found**: at most 64, each with its peer and when it was last heard. A new one takes the place of the one silent for longest. After 10 s of silence it goes away; the time doesn't count during a pairing, when nothing is searched. The list is emptied when the radio goes off.
- Each entry has `name`, `kind`, `signal` (dBm; missing if not known) and `close` (true or false: -60 or more). The limit is one constant, `CLOSE_SIGNAL`.
- `resolver_changed` for the entry when it comes, changes or goes. Read-only: `update` is `ERROR_NOT_SUPPORTED`.

## Pairing (`kernel/bluetooth/pairing.h`, `pairing.c`)

A program sets an empty object: `db_set_empty(paired, "02:00:00:00:00:01", DB_OBJECT)`, then flushes.

| The update | Answer |
|---|---|
| Not an address, a value that isn't an empty object, more than one new entry, or one together with a removal | `ERROR_BAD_REQUEST` |
| Not in `nearby` | `ERROR_NOT_FOUND` |
| Another pairing is running, also that of the start | `ERROR_IN_USE` |
| Already connected, or the radio is off | `ERROR_BAD_REQUEST` |
| 8 are paired, and this isn't one of them | `ERROR_NO_MEMORY` |

Otherwise it is `OK` at once, and in the thread:

1. `bluetooth_stop_search`, then `bluetooth_pair(d, &address, number_required)`. `number_required` is true unless the peer is close or `pair_without_number` is on.
2. `state` is `pairing`. `type_number_event`: `number` appears, a text with 6 digits.
3. `paired_event`:
   - `OK`: into the list with this key, saved, `set_paired`; `number` goes, `state` is `connected`, or `away` if `connected_event` said so meanwhile. An older entry with the same permanent address goes away.
   - An error: `state` is `failed`, and `error` says why: `too far: hold it closer and try again` for `ERROR_BLUETOOTH_NO_NUMBER`, `a wrong number, or it went away` for `ERROR_BLUETOOTH_NOT_PAIRED`.
4. The search goes on, if it is still wanted.

- Removing the entry during its pairing gives it up: `bluetooth_stop_pairing`. So does the radio going off, or the driver going away; `failed` then, with `error`.
- Adding a failed entry again tries again. One that is paired but away can be paired again: if that fails, the earlier pairing stays, `set_paired` gives it again to the driver, and `state` is `failed` until it connects.
- Failed entries that were never paired aren't saved and don't count among the 8. At most 8 of them; then the oldest goes.
- 65 s without `paired_event`: given up, with a line in the log. The driver promises 60.
- The number isn't in the log here, only in the entry.

An internal function, `pairing_start(address, for_start)`, is used by both this and 7.16c.

## The part

Values: `searching`, `pairing` (yes or no), the list `nearby`.

## Tests

`test/kernel/bluetooth-pairing.c`, `fresh`, both platforms, a fake driver that the test commands:
- Opened twice and closed twice: one search; it goes on after its end; a subscription keeps it. 10 s of silence (the time given as an argument, so that nothing waits); 65 peers; a peer without a name, and then with it; `signal` 0.
- Each line of the table. Signals of -60 and -61, with and without `pair_without_number`: what `number_required` was.
- The subscriber sees `pairing`, the number with its leading zeros, `connected`. Each failure. Removed in the middle; the radio off in the middle; the driver restarted in the middle.
- `connected_event` before and after `paired_event`. A permanent address that differs: the key stays, also after the module read the NVRAM again. Paired again under another address: only one is left.
- Again after a failure; again while away, with failure and with success.
- 8 paired and a ninth.

`test/pc/bluetooth.c`, the whole kernel with the emulator's peers: the keyboard with its number, the mouse (-60, close), the speaker, the simple keyboard; `bt_fail_next_pairing`; a restart of the emulator, and they come back; forgotten, and they don't.

`make test-all`, `make test-threads`.

## Documents

`doc/internals/bluetooth.md`: an example of a program that searches and pairs; the errors. `emulator.md`. The Code map.

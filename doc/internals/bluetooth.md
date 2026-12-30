# Bluetooth

The module `bluetooth` turns the radio on, remembers which keyboards and mice are paired, and shows it all in
`/dev/bluetooth`. A paired keyboard types as any other, in [`/dev/keyboard/events`](input.md). It is in
`kernel/bluetooth/`, above a driver of [bluetooth.h](drivers.md#bluetoothh).

Searching and pairing aren't built yet, so for now the list only has what the NVRAM already had.

- [/dev/bluetooth/paired](#devbluetoothpaired)
- [/dev/bluetooth/settings](#devbluetoothsettings)
- [The part bluetooth](#the-part-bluetooth)
- [In the NVRAM](#in-the-nvram)
- [Inside](#inside)

`/dev/bluetooth` is there while the computer has a radio. On the Nano it comes about 2 s after the start, with the C6.
It stays during a restart of the driver, and also if that fails. When the device goes away for good, what was open
gives `ERROR_GONE`. Only the first radio is used.

## /dev/bluetooth/paired

A [database](database.md) with one object for each that is paired, at most 8, the oldest first. The key is its address,
in capitals:

```toml
["C4:12:F5:0A:33:01"]
name = "Rii RK302"
kind = "keyboard"
state = "connected"
```

| Key | |
|---|---|
| `name` | empty if it never told |
| `kind` | `keyboard`, `mouse` or `other` |
| `state` | `connected`, or `away`: off, asleep or too far. It connects by itself when it comes back |

- **To forget one**, remove its key. It is disconnected, and must be paired again. Several can be removed in one flush.
- **[Subscribers](database.md#hearing-of-changes)** hear when `state` changes.
- An address can also be written in small letters, but not to subscribe.
- The address is the one that it was added with. The peer may use another one since.

```c fragment
Database *paired;

if (db_open("/dev/bluetooth/paired", OPEN_WRITE, &paired, NULL, 0) == OK) {
    db_remove(paired, "C4:12:F5:0A:33:01");
    db_close(paired);
}
```

| Error of the flush | |
|---|---|
| `ERROR_NOT_FOUND` | nothing with this address is paired |
| `ERROR_NOT_SUPPORTED` | any other change |

## /dev/bluetooth/settings

| Key | Type | | In `/settings/system` |
|---|---|---|---|
| `on` | bool | whether the radio is on, `true` at first | `bluetooth/on` |
| `pair_without_number` | bool | one that can't type a number may pair also from far away, `false` at first | `bluetooth/pair_without_number` |

- **A change counts at once.** With `on` false, all that is connected goes `away`.
- **They are kept** through restarts, in [`/settings/system`](settings.md), 2 seconds after the last change. A change
  made there counts only from the next start on.
- All the changes of a flush are made, or none.

| Error of the flush | |
|---|---|
| `ERROR_NOT_FOUND` | there is no such key |
| `ERROR_BAD_REQUEST` | not a bool |
| `ERROR_NOT_SUPPORTED` | a key can't be removed or moved |

## The part bluetooth

| Value | |
|---|---|
| `on`, `pair_without_number` | as in the settings. `set bluetooth.on no` in kshell is the same as a change there |
| `radio` | what it is: `on`, `off`, or `none` while there is no device |
| `paired` | the list: `name`, `address`, `kind` and `connected` of each |

The keys of the pairings are shown nowhere.

## In the NVRAM

The list is one value, `bt-paired`, through [stored.h](stored.md). It is written only when the list changes, and only if
the bytes are others.

| Bytes | |
|---|---|
| 1 | the format, 1 |
| 1 | how many, up to 8 |
| | then for each: |
| 7 | the address that is its key: 6 bytes, and 1 if the peer made it up |
| 7 | the peer's own address, the same way |
| 48 | its name, with zeros after it |
| 1 | its kind: 0 keyboard, 1 mouse, 2 other |
| 2 | the size of its keys, up to 256, the low byte first |
| | the keys, which only the driver understands |

| What goes wrong | |
|---|---|
| There is no value | nothing is paired |
| Another format, or damaged | a line in the log, and nothing is paired. The next change writes over it |
| It can't be read | a line in the log, and nothing is paired |
| It can't be written, or not be read before that | a line in the log. The change counts until the computer restarts |

## Inside

- **One thread**, `bluetooth`, makes all the calls to the driver and to the NVRAM, with no lock of the module held. The
  events, the databases and the part only change the state, under the lock, and wake it. It then makes the driver what
  the state says: first the list, then the radio.
- It waits for the settings and reads the list before `/dev/bluetooth` appears, so nobody finds the list empty by
  mistake.
- After a restart the driver has no list, and its radio is off: the same steps give it both.
- A driver that doesn't take the list is a line in the log, and the radio is turned on without it.
- `bluetooth.c` has the events, the thread, the settings and the part; `paired.c` has the list, its bytes and its
  database.

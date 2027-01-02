# Bluetooth

The module `bluetooth` turns the radio on, searches for keyboards and mice, pairs them, remembers them, and shows it all
in `/dev/bluetooth`. A paired keyboard types as any other, in [`/dev/keyboard/events`](input.md). It is in
`kernel/bluetooth/`, above a driver of [bluetooth.h](drivers.md#bluetoothh). A program may use
[`base2h`](../developer/b2h-bluetooth.md) instead.

On the Nano a paired keyboard works as any other. A mouse only connects: nothing reads its movement yet.

- [The start without a keyboard](#the-start-without-a-keyboard)
- [/dev/bluetooth/nearby](#devbluetoothnearby)
- [/dev/bluetooth/paired](#devbluetoothpaired)
- [Pairing](#pairing)
- [/dev/bluetooth/settings](#devbluetoothsettings)
- [The part bluetooth](#the-part-bluetooth)
- [In the NVRAM](#in-the-nvram)
- [Inside](#inside)

`/dev/bluetooth` is there while the computer has a radio. On the Nano it comes about 2 s after the start, with the C6.
It stays during a restart of the driver, and also if that fails. When the device goes away for good, what was open
gives `ERROR_GONE`. Only the first radio is used.

## The start without a keyboard

A computer that has no keyboard when it starts searches for a Bluetooth one, and pairs with it by itself. What the user
should do is in `/dev/bluetooth/first_keyboard`, and each new message is also a line in the log. The program
[`terminal`](../user/terminal.md#without-a-keyboard) shows it on the monitor, and so does kshell.

| `state` | When | Message |
|---|---|---|
| `wait` | the first 3 s after the radio came | |
| `wake` | no keyboard after 3 s, and one is paired: until 10 s | `No keyboard. Press a key on Rii RK302.` |
| `search` | after that, or after 3 s if none is paired | `No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer.` With one paired, also `Or press a key on Rii RK302.` |
| `number` | the new one must type | `Type 042317 on Rii RK302, then Enter.` |
| `done` | there is a keyboard, or the radio is off | `Keyboard connected.`, if there was another message before and a keyboard is there |

- **Any keyboard ends it**, USB's too, also while kshell has it. If another one is being paired, that is given up.
- **`done` is for good**: a keyboard that is lost later doesn't begin it again.
- **Which one**: every 2 s, the keyboard with the strongest signal of those heard for a second or more. The rule of
  [Pairing](#pairing) holds: one that can't type a number must be close.
- **One that failed** gives the others their turn. It is tried again after 30 s, or, if it was too far, only when it is
  close. The 16 last ones are remembered.
- **With 8 paired**, the oldest that isn't connected is forgotten, once the new one has paired. If all are connected, a
  line in the log says so, and nothing can be paired until one is removed or leaves.
- **A pairing that a program asks for goes first**: it ends the one of the start, which goes on afterwards.
- After a pairing that worked it waits up to 10 s for the keyboard to appear, before it tries another.

`/dev/bluetooth/first_keyboard` is a [database](database.md):

```toml
state = "number"
number = "042317"
name = "Rii RK302"
paired = false
message = "Type 042317 on Rii RK302, then Enter."
```

| Key | |
|---|---|
| `state` | one of those above |
| `number` | the 6 digits to type. Only in `number` |
| `name` | of the one that types, or of the one that is paired. Missing if it isn't known, or if several are paired |
| `paired` | whether a keyboard is paired, which a key could wake. `false` in `done` |
| `message` | what to do, as in the table above. Missing in `wait` and `done`. It changes whenever another key does |

Setting `state` to `search` begins again from there, whatever was tried before.

| Error of the flush | |
|---|---|
| `ERROR_BAD_REQUEST` | it isn't `done`, there is a keyboard, or the radio is off |
| `ERROR_NOT_SUPPORTED` | any other change |

`kernel/bluetooth.h` has the texts, for who shows them:

```c fragment
void bluetooth_first_message(const char *state, const char *name,
                             const char *number, bool paired_too,
                             char *text, size_t size);
```

It takes the four values of the database; `name` and `number` may be NULL or empty. 160 bytes are enough for `text`. In
`wait` it is empty.

## /dev/bluetooth/nearby

A [database](database.md) of what a search finds, at most 64, in the order in which they were found. The key is the
address:

```toml
["C4:12:F5:0A:33:01"]
name = "Rii RK302"
kind = "keyboard"
signal = -52
close = true
```

| Key | |
|---|---|
| `name` | empty until it tells |
| `kind` | `keyboard`, `mouse` or `other` |
| `signal` | how strong it is heard, in dBm, the average of a second. Missing if not known |
| `close` | whether `signal` is -60 or more: it is so near that it may pair without a number |

- **The computer searches while somebody has it open**, also only to subscribe, and stops when the last one closes it.
  With the radio off it is empty, and the search begins when the radio is on. The [start without a
  keyboard](#the-start-without-a-keyboard) searches too.
- **Who is silent for 10 s leaves it.** The time of a pairing doesn't count, since nothing is searched meanwhile. A 65th
  takes the place of the one silent for longest.
- What is connected isn't found by a search, so it leaves too.
- It can't be changed: the flush gives `ERROR_NOT_SUPPORTED`.

## /dev/bluetooth/paired

A database with one object for each that is paired, at most 8, the oldest first, and for those whose pairing is running
or failed. The key is its address, in capitals:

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
| `state` | `connected`, or `away`: off, asleep or too far. It connects by itself when it comes back. Also `pairing` and `failed`: see [Pairing](#pairing) |
| `number` | the 6 digits to type on it, then Enter. Only in the middle of a pairing, and only if it can type |
| `error` | why it failed, for a person to read. Only with `failed` |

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

| Error of the flush, when removing | |
|---|---|
| `ERROR_NOT_FOUND` | nothing with this address is there |
| `ERROR_NOT_SUPPORTED` | a value inside an entry was changed or removed, or an entry was moved |

## Pairing

Adding an empty object to `paired` pairs with that address, which must be in `nearby`. The flush returns at once, and the
entry then tells how it goes:

| `state` | |
|---|---|
| `pairing` | it is running. If `number` appears, it must be typed on the new keyboard |
| `connected` | done, and kept. `away` if it left in that moment |
| `failed` | `error` says why |

This program pairs with the first keyboard that it finds:

```c fragment
Database *nearby, *paired;
Stream *changes;
Keys *keys;
DbValue value = { 0 };
char address[20], key[40], text[64] = "";

db_open("/dev/bluetooth/nearby", OPEN_READ, &nearby, NULL, 0);
db_open("/dev/bluetooth/paired", OPEN_WRITE, &paired, NULL, 0);

/* Until a keyboard is there. */
db_subscribe(nearby, "", &changes);
while (strcmp(text, "keyboard") != 0) {
    stream_read(changes, text, sizeof text, NULL, FOREVER);
    db_keys_start(nearby, "", &keys);
    while (strcmp(text, "keyboard") != 0 &&
           db_keys_next(keys, address, sizeof address, &value) == OK) {
        snprintf(key, sizeof key, "%s/kind", address);
        db_get_text(nearby, key, text, sizeof text, NULL);
    }
    db_keys_end(keys);
}
stream_close(changes);

db_subscribe(paired, address, &changes);
db_set_empty(paired, address, DB_OBJECT);
if (db_flush(paired) == OK)
    do {
        stream_read(changes, text, sizeof text, NULL, FOREVER);
        snprintf(key, sizeof key, "%s/number", address);
        if (db_get_text(paired, key, text, sizeof text, NULL) == OK)
            show_number(text); /* "type 042317, then Enter" */
        snprintf(key, sizeof key, "%s/state", address);
        db_get_text(paired, key, text, sizeof text, NULL);
    } while (strcmp(text, "pairing") == 0);
```

- **Without a number.** One that can't type it, such as a mouse, only pairs if it is `close`, or with the setting
  `pair_without_number`. This is decided when it is added. It keeps a neighbor's keyboard out.
- **One at a time.** The search stops meanwhile, and goes on after it.
- **To give up**, remove the entry.
- **To try again**, add it again. An entry that failed and was never paired isn't kept through a restart, and doesn't
  count among the 8. There are at most 8 of these too: then the oldest goes.
- **One that is `away` can be paired again**, such as after it forgot this computer. If that fails, the earlier pairing
  is kept, and `failed` stays until it connects.
- **The address may change.** If the peer was paired before with another address, that older entry goes away.
- The number isn't in the log, only in the entry. The one of the [start without a
  keyboard](#the-start-without-a-keyboard) is in both.

| Error of the flush, when adding | |
|---|---|
| `ERROR_BAD_REQUEST` | not an address, or its value isn't an empty object |
| | more than one was added, or one together with a removal |
| | it is already connected, or the radio is off |
| `ERROR_NOT_FOUND` | it isn't in `nearby` |
| `ERROR_IN_USE` | another pairing that a program asked for is running |
| `ERROR_NO_MEMORY` | 8 are paired already, and this isn't one of them |

| `error` | |
|---|---|
| `too far: hold it closer and try again` | it can't type a number, and wasn't close |
| `a wrong number, or it went away` | also if it refused |
| `the radio was turned off`, `the radio stopped` | in the middle. The second: its driver restarted, or the device is gone |
| `it took too long` | the driver didn't end it in 65 s, which also is a line in the log |
| another | the driver's error, as text |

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
| `searching`, `pairing` | whether it is doing that now |
| `paired` | the list: `name`, `address`, `kind` and `state` of each. The number isn't shown here |
| `nearby` | the list: `name`, `address`, `kind`, `signal` (0: not known) and `close` of each |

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
| It can't be read | a line in the log, and nothing is paired. If it can be read before the next save, those old ones go in front of the new, as many as fit in the 8 |
| It can't be written, or not be read before that | a line in the log. The change counts until the computer restarts |

## Inside

- **One thread**, `bluetooth`, makes all the calls to the driver and to the NVRAM, with no lock of the module held. The
  events, the databases and the part only change the state, under the lock, and wake it. It then makes the driver what
  the state says: it ends a pairing that was given up, gives the list, turns the radio on or off, stops or begins the
  search, and begins a pairing. It also wakes when a time comes: 10 s of silence, 65 s of a pairing, or every
  500 ms until the start has a keyboard.
- The driver always gets the list again after a pairing, also one that failed or was given up. So it disconnects one that
  was paired too late, and still has the earlier pairing of one that was tried again.
- It waits for the settings and reads the list before `/dev/bluetooth` appears, so nobody finds the list empty by
  mistake.
- After a restart the driver has no list, and its radio is off: the same steps give it both.
- A driver that doesn't take the list is a line in the log, and the radio is turned on without it.
- `bluetooth.c` has the events, the thread, the settings and the part; `nearby.c` the search, what it found and its
  database; `pairing.c` the pairing that is running; `first-keyboard.c` the start without a
  keyboard; `paired.c` the list, its bytes and its database; `peer.c` what the
  two lists have in common.

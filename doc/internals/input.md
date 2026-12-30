# Input

The module `input` joins all [keyboards](drivers.md#keyboardh) in one stream of short texts, `/dev/keyboard/events`, with
the name of each key and the character it types. It joins all [mice](drivers.md#mouseh) in another,
`/dev/mouse/events`. What the user chose for them is in `/dev/keyboard/settings` and `/dev/mouse/settings`. It is in
`kernel/input/`.

- [/dev/keyboard/events](#devkeyboardevents)
- [Reading](#reading)
- [Writing](#writing)
- [Repeats, locks and keyboards that go away](#repeats-locks-and-keyboards-that-go-away)
- [/dev/mouse/events](#devmouseevents)
- [The settings](#the-settings)
- [The part input](#the-part-input)
- [Layouts](#layouts)
- [Dead keys](#dead-keys)
- [Names of the keys](#names-of-the-keys)
- [input/key.h](#inputkeyh)
- [input/layout.h](#inputlayouth)
- [Inside](#inside)

## /dev/keyboard/events

Each message is one event, without a newline:

```
KEY SIGN HELD [space CHARACTER]        nothing between the first three
```

| Typed | Messages |
|---|---|
| `a` | `A+ a`, `A- a` |
| `a`, held for a while | `A+ a`, `A* a`, `A* a`, `A- a` |
| `A`, with the left Shift | `LS+s`, `A+s A`, `A-s A`, `LS-` |
| Ctrl+Alt+Delete | `LC+c`, `LA+ca`, `DL+ca`, `DL-ca`, `LA-c`, `LC-` |
| Space | `SP+  `, `SP-  ` |
| `+`, on a German keyboard | `++ +`, `+- +` |

- KEY is the key's [name](#names-of-the-keys), which follows the [layout](#layouts).
- SIGN is `+` when it is pressed, `*` when it repeats and `-` when it is released. A key's name may be a sign too, so
  look for the sign from the second byte on: the first is always of the name.
- HELD is what is held after the event, of all keyboards: `s` Shift, `c` Ctrl, `a` Alt, `w` Windows, in this order. The
  right Alt isn't there in layouts that have third characters on it.
- CHARACTER is one, in UTF-8, or none. A release has that of its press, even if Shift was released in between.
- A message has at most 16 bytes.

A program that wants text takes the characters of `+` and `*`. A game takes `+` and `-`, and ignores `*`.

## Reading

```c fragment
Stream *keys;
char text[16];
size_t size;

stream_open("/dev/keyboard/events", OPEN_READ, &keys, 0);
while (stream_read(keys, text, sizeof text, &size, FOREVER) == OK)
    printf("%.*s\n", (int)size, text);
```

- **Only one reads.** The open of a second one is `ERROR_IN_USE`, until the first one closes. The actions `find` and
  `read` of [`do resolver`](resolver.md#looking-and-commanding) open it to read too, so they are refused as well.
- **With nobody reading, events are dropped**, so a new reader starts with none. It doesn't get the release of a key
  that was pressed before, but a Shift that was already held counts.
- **A reader that falls behind** by more than 64 messages loses all of them. The next read is `ERROR_STREAM_LOST`,
  once. After it come the releases of every key that this reader takes for held, without HELD. When such a key is
  really released, nothing more is said.

## Writing

Anyone can open it with `OPEN_WRITE`, also while somebody reads, and as many as want to: a program on the PC types so.
What they write goes to the reader as it is. The layout doesn't matter, so a test can type any character.

```c fragment
stream_open("/dev/keyboard/events", OPEN_WRITE, &typist, 0);
stream_write(typist, "A+ é", 5, NULL, FOREVER);
stream_write(typist, "A- é", 5, NULL, FOREVER);
```

From a [script on the PC](pc-tool.md#keyboard-and-mouse), which `scripts/pc-link.py type` and `key` do too:

```python
computer.type("é")        # É+ é, É- é
computer.press("c+C")     # LC+c, C+c, C-c, LC-
```

- It can't be read through this open: `ERROR_NOT_SUPPORTED`.
- One write is one message. If it isn't one, it is `ERROR_BAD_REQUEST`: KEY must be one character or a name of the
  [table](#names-of-the-keys), and CHARACTER can't be a control character. HELD can be in any order.
- When 64 messages wait, a write waits for room, up to its limit. Without a reader it is `OK` at once.
- What is written doesn't change what the keyboards hold, nor their locks.
- Those who write can hold 16 keys, all together; one more press is `ERROR_BAD_REQUEST`. When the last of them closes,
  the keys that are still held are released, without HELD.

## Repeats, locks and keyboards that go away

- **Repeats**: only the last key pressed repeats, after 500 ms, 30 times per second. It stops when it is released, when
  another key is pressed, or when Shift, Ctrl, Alt or Windows is released. Those four, the locks and dead keys never
  repeat. The times are [settings](#the-settings). A repeat isn't sent while another message waits, so a slow reader doesn't go on typing afterwards.
- **Locks**: Num Lock is on at the start. The lights of all keyboards show the same.
- **All keyboards are one**: Shift on one and a letter on the other give a capital. The same key held on two gives two
  presses and two releases. At most 32 keys can be held; the others are ignored.
- **A keyboard that goes away** releases what it held. This is so too when [kshell](kernel-kshell.md) opens and
  borrows the keyboards. The locks stay.

## /dev/mouse/events

Each message is one event, without a newline and with at most 16 bytes:

| Message | |
|---|---|
| `12 -3` | it moved this much since the last one; right and down are positive |
| `@412 230` | the pointer is now there; only those who write send it, never a mouse |
| `l+`, `l-` | the left button was pressed, released |
| `r+`, `m+` | the right one, the middle one |
| `4+` to `32+` | the other buttons, by their number |
| `w+`, `w-` | the wheel turned one step, up or down |

Whoever draws the pointer keeps its position, and which buttons are held.

One reads and anyone writes, as with the keyboard: what [Reading](#reading) and [Writing](#writing) say of the second
reader, of losing, and of who closes with something held is so here too, with buttons in place of keys. A mouse that
goes away releases its own buttons. One stream losing messages doesn't affect the other. What is only of the mouse:

- **Movements join.** A movement is added to the last message that waits, if that is a movement too, whoever sent it.
  So a slow reader gets one message with the sum, and never loses anything only because the mouse moves. A sum beyond
  32767 begins another message. In the same way, a position takes the place of a position.
- **Speed.** What a mouse moves is multiplied by [`speed`](#the-settings), a percentage. What is left of the division counts in the next
  movement, so at 50 two movements of 1 give `1 0`. What is written isn't changed.
- **Wheel.** Each step is a message, and one event of a driver gives at most 8.
- **What is written** has whole numbers from -32767 to 32767, not negative after `@`, with one space between them. The
  first three buttons have only their letters: `1+` is `ERROR_BAD_REQUEST`, as is anything else.

```c fragment
stream_open("/dev/mouse/events", OPEN_WRITE, &hand, 0);
stream_write(hand, "@412 230", 8, NULL, FOREVER);
stream_write(hand, "l+", 2, NULL, FOREVER);
stream_write(hand, "l-", 2, NULL, FOREVER);
```

## The settings

Two [databases](database.md), the same for all who open them:

| Database | Key | Type | | In `/settings/system` |
|---|---|---|---|---|
| `/dev/keyboard/settings` | `layout` | text | one of [these](#layouts), `us` at first | `input/layout` |
| | `layouts` | list | what `layout` can be. Only to read | |
| | `repeat_delay` | int | ms until the first repeat, 100 to 2000, 500 at first | `input/repeat_delay` |
| | `repeat_rate` | int | repeats per second, up to 60, 30 at first. 0: none | `input/repeat_rate` |
| `/dev/mouse/settings` | `speed` | int | a percentage, 10 to 1000, 100 at first | `input/mouse_speed` |

```c fragment
Database *keyboard;

if (db_open("/dev/keyboard/settings", OPEN_WRITE, &keyboard, NULL, 0) == OK) {
    db_set_text(keyboard, "layout", "br");
    db_close(keyboard);
}
```

- **They are kept** through restarts, in [`/settings/system`](settings.md). Each is saved 2 seconds after its last
  change. A change made there counts only from the next start on.
- **A change counts** from the next key or movement on. A key that is held goes on with the time that was already set
  for its next repeat. All the changes of a flush are made, or none.
- **A number out of range** becomes the nearest one that is allowed, also when it comes from the card. A layout that
  doesn't exist, or a value of another type, on the card: a line in the log, and the default counts.
- **Before the card is read**, at the start of the computer, the defaults count.
- **[Subscribers](database.md#hearing-of-changes)** hear also of the changes made in [the part](#the-part-input).

| Error | |
|---|---|
| `ERROR_NOT_FOUND` | there is no such key |
| `ERROR_BAD_REQUEST` | a value of another type, or an unknown layout |
| `ERROR_NOT_SUPPORTED` | a key can't be removed or moved, nor `layouts` changed |

## The part input

| Value | |
|---|---|
| `layout`, `repeat_delay`, `repeat_rate` | as in [the settings](#the-settings) of the keyboard |
| `keyboards` | how many are connected |
| `keyboard_in_use` | somebody reads `/dev/keyboard/events` |
| `lost` | times that the reader of the keyboard fell behind |
| `speed` | as in the settings of the mouse |
| `mice` | how many are connected |
| `mouse_in_use` | somebody reads `/dev/mouse/events` |

The log has a line for each time that either reader fell behind. `layout`, `repeat_delay`, `repeat_rate` and `speed`
can be changed, such as with `set input.layout br` in kshell. That is the same as a change in the settings, and is
saved too, but a number out of range is refused.

## Layouts

A layout says which character each key types. A driver sends only a number, USB's, which is the key's place on the
keyboard: 20 is the key right of Tab, `q` on a US keyboard and `a` on a French one.

| Setting | Name |
|---|---|
| `us` | US |
| `us-intl` | US International |
| `br` | ABNT2 |
| `gb` | UK |
| `de` | German |
| `fr` | French |
| `es` | Spanish |
| `it` | Italian |
| `pt` | Portuguese |

- A key has up to four characters: alone, with Shift, with the right Alt, and with both. On `us` the right
  Alt is only another Alt.
- Caps Lock acts as Shift on letters, `Ç` included, and not on digits. With Shift, letters are small again. A key whose
  letter has no capital in the layout, such as the French `é`, stays as it is.
- The number pad gives digits with Num Lock on and without Shift.
- With Ctrl, Alt or the Windows key held, no key has a character: it is a shortcut.
- Enter, Tab, Backspace, Escape and Delete have no character, only a name.

The tables are those of the [Fortuna Graphics Card](https://github.com/fortuna-computers/fortuna-graphics-card), whose
tool `xkb-convert` makes them from Linux's layouts. They are in `kernel/input/layouts/`, 1.3 KB each, and aren't edited
here. They have no pointers, so all of it is constant data, which can stay in the flash.

## Dead keys

A dead key types nothing: its accent goes on the next character. On `us-intl`, `'` and then `a` is `á`.

| After `'` | Gives |
|---|---|
| `a` | `á` |
| `c` | `ç` |
| Space | `'` |
| `'` | `´` |
| `x`, which takes no accent | `x`; the accent is lost |
| another dead key | nothing; that one waits instead |
| Shift, the other keys that are held, and the locks | nothing; the accent still waits |
| an arrow, Enter, or any key with Ctrl or Alt | the accent is lost |

One table of 524 pairs says what each accent makes of each character, for all layouts.

## Names of the keys

A name of one character is what is printed on the key, a letter as its capital: `A`, `1`, `Ç`, `+`. It follows the
layout, so the key that types `q` is `Q` on any keyboard. A dead key has its accent's name, as it is typed with a
space.

All other names begin with a capital letter and have two or three characters. They are the same in all layouts:

| Keys | Names |
|---|---|
| Enter, Escape, Backspace, Tab, Space | `EN` `ES` `BS` `TB` `SP` |
| Caps Lock, Scroll Lock, Num Lock | `CL` `SL` `NL` |
| F1 to F24 | `F1` to `F24` |
| Print Screen, Pause, Insert | `PS` `PB` `IN` |
| Home, End, Page Up, Page Down, Delete | `HM` `ED` `PU` `PD` `DL` |
| Left, right, up, down | `LT` `RT` `UP` `DN` |
| Menu | `MN` |
| Left Ctrl, Shift, Alt, Windows | `LC` `LS` `LA` `LW` |
| Right Ctrl, Shift, Alt, Windows | `RC` `RS` `RA` `RW` |
| Number pad: digits and point | `K0` to `K9`, `K.` |
| Number pad: `/` `*` `-` `+` Enter | `KD` `KX` `KM` `KP` `KE` |
| Number pad: `=` and `,`, where there are | `K=` `K,` |

With Num Lock off, or Shift held, a key of the number pad has the name of what it then does: `7` is `HM`, and `.` is
`DL`. Only `5`, which then does nothing, is still `K5`.

A key that isn't here and types nothing, such as those of the volume, has no name, and is to be ignored.

## input/key.h

`kernel/input/key.h`. It keeps nothing but what the caller gives it, and needs no lock.

In the functions below, `held` says which of the keys 224 to 231 are held, one `LAYOUT_MOD_` bit for each, and `locks` which
locks are on, with `LAYOUT_LOCK_` bits.

### key_name

```c fragment
bool key_name(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks,
              char name[KEY_NAME_SIZE]);
```

Writes the key's [name](#names-of-the-keys), in UTF-8, with a final zero. False if it has none; then `name` stays as
it was.

### key_character

```c fragment
uint32_t key_character(const KeyLayout *layout, DeadKey *dead, uint16_t key, unsigned held,
                       unsigned locks);
```

The character that the press of a key types, or 0. Call it for every press, in order, and not for releases: a
[dead key](#dead-keys) waits in `dead` for the next one.

`DeadKey` is all zeros at the start. Make it so again after a change of layout, or an accent of the old one
goes on the next character.

### key_is_fixed_name

```c fragment
bool key_is_fixed_name(const char *name);
```

Whether it is one of the [table](#names-of-the-keys), such as `DL`, and not what is printed on a key.

### key_modifier, key_lock

```c fragment
unsigned key_modifier(uint16_t key);
unsigned key_lock(uint16_t key);
```

The `LAYOUT_MOD_` bit of Shift, Ctrl, Alt or Windows, and the `LAYOUT_LOCK_` bit of a lock's key. 0 for any other key.

## input/layout.h

`kernel/input/layout.h`: the tables. `key.h` is made on them.

### layout_at

```c fragment
const KeyLayout *layout_at(size_t index);
```

The layouts one by one, from 0, in the order of the [table](#layouts). NULL after the last one. `KeyLayout` has its
`setting` and its `name`.

### layout_find

```c fragment
const KeyLayout *layout_find(const char *setting);
```

The layout with this setting, such as `us-intl`, or NULL. Capitals count.

### layout_char

```c fragment
uint16_t layout_char(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks);
```

What the table has for the key, or 0. Unlike `key_character`, it ignores Ctrl and Alt, and gives a dead key's mark
(`layout_is_dead`) and control characters.

### layout_compose

```c fragment
uint16_t layout_compose(uint16_t mark, uint16_t base);
```

What a dead key's mark makes of a character, or 0 if nothing.

## Inside

```
drivers --> queue of 64 --> thread "input" --> queue of 64 messages --> the reader
        key_event            typing_moved           events.c      ^
        (interrupts too)     keyboard.c                           +-- those who write
```

The mice have the same, with queues of their own, `mouse.c` in place of `keyboard.c`, and the same thread.

- `input.c` has the events of the drivers, which may come in interrupts and only go in a queue, the thread that
  empties it, the lights and the part. If that queue is full, all keys count as released. Movements of one mouse join
  there too.
- `keyboard.c` makes the messages. It takes the time as an argument, so tests need no waiting.
- `mouse.c` makes those of the mouse: the speed, the steps of the wheel, the buttons that are held.
- `events.c` is the stream, one for the keyboards and one for the mice. A module can't tell who calls `read`, so the reader and those who write get two different
  resources. It counts rounds: a new one begins at each open and at each loss. Each held key remembers the round in which
  its press was told, and its release is sent only in the same one.
- `message.c` makes the texts, and checks those that are written.
- `settings.c` has the values of [the settings](#the-settings), their two databases, and what is kept of them. The
  lock of the module covers them.
- `input_layout` (`input/input.h`) gives the layout chosen, without a lock.

# Input

From the keys that the [drivers of keyboards](drivers.md#keyboardh) send to what a program understands: the key's
name, and the character it types. Only this part of the module `input` is built, in `kernel/input/`, and nothing uses it
yet: `/dev/keyboard` and `/dev/mouse` come next.

- [Layouts](#layouts)
- [Dead keys](#dead-keys)
- [Names of the keys](#names-of-the-keys)
- [input/key.h](#inputkeyh)
- [input/layout.h](#inputlayouth)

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

In both functions, `held` says which of the keys 224 to 231 are held, one `LAYOUT_MOD_` bit for each, and `locks` which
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

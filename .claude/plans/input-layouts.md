# The keyboard layouts (7.12a)

Goal: from a key's number, what is held and the locks, to the key's name and character, in nine layouts, with dead keys. Pure code: no devices, no locks, no memory allocated. 7.12b and 7.12e use it.

Decisions: `modules/kernel/input.md`. Source: `../fortuna-graphics-card` (read-only), `src/input/layout.h`, `layout.c`, `layout_compose.c`, `layouts/*.c`; its `doc/modules/input.md` "Keyboard layouts" says how they behave.

## Files

- `kernel/input/layout.h`, `layout.c`: from the card's three files. In C17: `typedef enum : uint8_t` and `nullptr` go; no `#pragma once`, guards as here. The names of the settings are added.
- `kernel/input/layouts/`: `us.c`, `us-intl.c`, `br.c`, `gb.c`, `de.c`, `fr.c`, `es.c`, `it.c`, `pt.c`, `compose.c`, `layouts.c`. The tables' data byte by byte as there; only includes and names change. The first line says where they come from: the graphics card's repository, made by its `tools/xkb-convert`, not to be edited here.
- `kernel/input/key.h`, `key.c`: names and dead keys.
- `Makefile` (`KERNEL` lists the folders) and the Nano's list of kernel files (`platform/nano/kernel.cmake`) get the two new folders.

```c
/* layout.h: as the card's, and: */
const KeyLayout *layout_find(const char *setting); /* "us-intl"; NULL: none */
/* KeyLayout has `setting` ("us-intl") and `name` ("US International"). */

/* key.h */
#define KEY_NAME_SIZE 5 /* with the zero */

/* The key's name, such as "A", "DL" or "K5". False: a key without a name, to be ignored. */
bool key_name(const KeyLayout *layout, uint16_t key, unsigned held, unsigned locks, char *name);

/* A dead key waits here for the next one. All zeros at the start and after a change of layout. */
typedef struct { uint16_t waiting; } DeadKey;

/* The character of a press, or 0. */
uint32_t key_character(const KeyLayout *layout, DeadKey *dead, uint16_t key, unsigned held,
                       unsigned locks);
```

`held` is the card's `LAYOUT_MOD_`, one bit for each of the keys 224 to 231; `locks` its `LAYOUT_LOCK_`.

## Names

First the fixed codes, by the key's number, whatever the layout:

| Keys | Codes |
|---|---|
| 40-44 | `EN` `ES` `BS` `TB` `SP` |
| 57, 71, 83 (locks) | `CL` `SL` `NL` |
| 58-69, 104-115 | `F1` to `F12`, `F13` to `F24` |
| 70, 72, 73 | `PS` (Print Screen) `PB` (Pause) `IN` |
| 74-82 | `HM` `PU` `DL` `ED` `PD` `RT` `LT` `DN` `UP` |
| 84-88 | `KD` (/) `KX` (*) `KM` (-) `KP` (+) `KE` (Enter) |
| 89-98, 99 | `K1` to `K9`, `K0`, `K.` |
| 103, 133 | `K=` `K,` |
| 101 | `MN` (menu) |
| 224-231 | `LC` `LS` `LA` `LW` `RC` `RS` `RA` `RW` |

- 89 to 99 with Num Lock off, or with Shift: `ED` `DN` `PD` `LT` `K5` `RT` `HM` `UP` `PU` `IN` `DL`.
- All others: the layout's character without anything held, a letter as its capital (`a`-`z`, and U+00E0 to U+00FE but U+00F7: 0x20 less), in UTF-8. A dead key: its accent, that is, what it gives with a space (`layout_compose`), or `?` if it gives nothing.
- No character there: false.

So a name of one character is what is printed on the key, and all others begin with a capital letter and have two or three.

## Characters

- `layout_char`, then the dead keys as in the card's `press_char` (`src/input/input_core.c`).
- Then 0 for control characters (below 32, and 127): their code says it all. Space gives a space.
- With Ctrl or Alt held, 0, and a waiting dead key is dropped. The right Alt counts as Alt only without `has_altgr`. The Windows key too gives 0.
- A modifier or lock key gives 0 and leaves a waiting dead key; any other key without a character drops it.

## Tests

`test/kernel/input-layouts.c`, in `tests.txt`:

- Every layout is found by its setting; "xx", "" and "US" aren't.
- US: all printable characters of ASCII can be typed, each by the right key (compare with the rows of `test/kshell/keyboard.c`).
- One row of each other layout, letters, digits and the special key: `ç` on ABNT2 (51), `/` on 135, `é` on the French digit 2, `ß`, `ñ`, `ò`.
- Caps Lock: letters, not digits; with Shift, small again; `Ç`.
- Third character: `€` where the table has it, `RA` isn't Alt there; on US it is.
- Dead keys on US International: `'` and `a` is `á`, `'` and `c` is `ç`, `'` and space is `'`, twice, `'` and `x` is `x`, with Shift pressed between them, with an arrow, with Ctrl.
- The pad with Num Lock on, off, and with Shift: name and character.
- Names: each fixed code; no two of them are the same but those of the pad; `Ç`; the dead key's; `+`, `-` and `*` as names; keys 0 to 3, 232, 65535.
- The compose table is sorted.

`make test-all`. The tables take about 14 KB: say in the commit how much the Nano's image grew.

## Documents

New `doc/internals/input.md`, with the layouts, and the table of names. `tree.md` and `README.md` there. Create the Code map of `modules/kernel/input.md`.

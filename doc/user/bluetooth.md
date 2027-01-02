# Bluetooth

How to give the computer a Bluetooth keyboard or mouse, also when it has no other keyboard. A first keyboard needs nothing
else; for now all the rest is done in [kshell](kshell.md).

On the Nano a mouse pairs and comes back, but it doesn't move anything yet. A keyboard's media keys do nothing.

## Without a keyboard

Turn the computer on without a keyboard. After some 5 seconds the last row of the monitor, and the log, say what to do:

![screenshot: the shell's prompt, and in the last row, white on blue: "No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer."](img/terminal-notice.png)

1. Put the keyboard in pairing mode, as its manual says. Usually a light blinks.
2. Hold it very close to the computer, almost touching it. Of several keyboards, the closest goes first.
3. If a number appears, type it on that keyboard, then Enter:

```
Type 042317 on Rii RK302, then Enter.
```

When it works the message goes away, and the log says `Keyboard connected.` From then on that keyboard connects by itself.

- **A keyboard without a number**, such as one with few keys, pairs only when it is held close. That keeps your neighbor's
  out.
- **A wrong number**: wait. The same keyboard is tried again after half a minute, with a new number.
- **A USB keyboard** works at once, and ends the search.

## When a keyboard is already paired

It may only be asleep, so the computer first asks for it:

```
No keyboard. Press a key on Rii RK302.
```

If nothing comes, 10 seconds after the start it also searches for a new one. Pressing a key on the old one still works.

## Pairing in kshell

With a keyboard, or from a PC, `pair` adds another device:

```
kshell> pair
Searching. Put the new device in pairing mode. Esc leaves.
1  Bluetooth Keyboard  keyboard  -52 dBm  close
2  MX Anywhere         mouse     -70 dBm
Which one? 1
Type 042317 on the new device, then Enter.
Bluetooth Keyboard is connected.
```

1. Put the device in pairing mode.
2. When it is in the list, type its number and Enter.
3. If a number to type appears, type it on the new keyboard, then Enter.

- **The list** comes again when it changes, at most once a second. A device keeps its number until `pair` ends. The dBm are
  how strong it is heard, and change alone brings no new list: nearer to 0 is stronger.
- **What shows**: keyboards and mice, or anything else if there are none. At most 20. One that hasn't told its name shows
  its address.
- **A mouse, or a keyboard that can't type a number,** only pairs when it is marked `close`: hold it almost touching the
  computer.
- **If it fails**, the reason shows, and the search goes on.
- **Esc or Ctrl-C** leaves, also in the middle of a pairing, which is then given up. If that device was paired before, it
  is forgotten, and a line says so.

`pair list` shows what is paired: the name, the address, the kind, and whether it is `connected` or `away`.
`pair forget NAME` forgets one, by its name or its address. If two have the same name, it asks for the address. Tab
completes both. These two also work in a [script](pc-link.md#kshell), and with Bluetooth off.

## If nothing happens

- **The search begins at the start, and when [kshell](kshell.md#without-a-keyboard) opens.** If you lose the keyboard later,
  press BOOT: kshell then shows the messages.
- **Bluetooth may be off**, in the [settings](settings.md#bluetooth). Then nothing is searched for: use a USB keyboard or the
  PC to turn it on.
- **The computer remembers 8 keyboards and mice.** A new keyboard takes the place of the oldest that isn't connected.

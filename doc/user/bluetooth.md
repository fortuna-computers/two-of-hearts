# Bluetooth

How to give the computer a Bluetooth keyboard when it has no other. For now what it asks for is only in the log, which
you see from a PC with the [PC tool](pc-link.md), and not on the computer's own screen.

On the Nano the computer searches, but can't pair yet.

## Without a keyboard

Turn the computer on without a keyboard. After some 5 seconds it says:

```
No keyboard. Put a Bluetooth keyboard in pairing mode and hold it close to the computer.
```

1. Put the keyboard in pairing mode, as its manual says. Usually a light blinks.
2. Hold it very close to the computer, almost touching it. Of several keyboards, the closest goes first.
3. If a number appears, type it on that keyboard, then Enter:

```
Type 042317 on Rii RK302, then Enter.
```

When it works the computer says `Keyboard connected.` From then on that keyboard connects by itself.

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

## If nothing happens

- **The search happens only at the start.** If you lose the keyboard later, restart the computer.
- **Bluetooth may be off**, in the [settings](settings.md#bluetooth). Then nothing is searched for: use a USB keyboard or the
  PC to turn it on.
- **The computer remembers 8 keyboards and mice.** A new keyboard takes the place of the oldest that isn't connected.

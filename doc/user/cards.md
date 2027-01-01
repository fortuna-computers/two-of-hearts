# SD cards

Cards with FAT or exFAT, as they are sold, work without preparing anything. A card is ready a
moment after it is put in.

## The home folder

The system creates a folder `home` on the card, if there is none: when the computer starts, or, for a card put in later,
when a new [shell](shell.md) opens, such as after `exit`. It is where your own files go. The shell starts there, as
`/home`, which is the same as `/sd/home`, so `cd /sd` shows the whole card.

If it can't be used, as on a read-only card without it, or when a file has the name `home`, the shell starts in `/sd`,
and [the log](kshell.md) says why.

## Taking a card out

There is nothing to do first: wait until about a second after the last writing, then take it
out. The computer saves by itself what was written. A program that never stops writing is
saved every 5 seconds.

If the card is taken out during a write, or the power goes, the end of what was being written
may be lost. Programs that had files open on the card get an error, also if the same card comes
back.

## The card itself

`/dev/sd/data` has all the bytes of the card, only to read, also if it has no format. `/dev/sd/settings` has its
`name`, `maker`, `serial_number`, `size` and `read_only`, and the `free` bytes while its files can be used. A second
card is `/dev/sd2`.

## Libraries

Programs look for their libraries in the folder `lib` of the card, `/sd/lib`, if the computer itself doesn't have them. A
program that came with a library, such as `text.1`, needs it there. Without it the program doesn't start, and the log
says what is missing:

```
program: ERROR: cannot start hello: no library text.1, which it needs
```

## Formatting a card

`format sd`, in [kshell](kshell.md#formatting-a-card), makes any card empty, as FAT32 or exFAT, and
restarts the computer.

## "May need a repair"

```
fs: ERROR: sd: was not finished when it was last used, and may need a repair
```

The card was taken out, or the power went, while something was being written. The files can
be used, but some space may be lost: used, and of no file. In rare cases a file that was being
renamed has two names; don't remove either of them before the repair.

There is no repair program here yet. On a PC, Windows offers to repair the card when it is put
in, and on Linux use `fsck.fat` or `fsck.exfat`. Until then the message comes back each time.

[Kshell](kshell.md) says it too, in `check`:

```
fs: no_repair_needed is 3, normally at least 4
```

`show fs` says which card it is.

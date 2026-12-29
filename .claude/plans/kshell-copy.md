# Kshell: `cp` and `mv` (4.3e)

Goal: copies and moves from kshell, with a question, a progress line and Ctrl-C. After 4.3b, 4.3d (`path_split`) and 7.7b.

Decisions: `modules/kernel/kshell.md` "The commands on resources (4.3)"; `modules/kernel/copy.md`. The calls: `files_copy`, `files_move`, `copy_cancel`, `CopyProgress` (`kernel/copy.h`).

## How (`kshell/commands-copy.c`)

`cp [-f] FROM TO`, `mv [-f] FROM TO`; both take whole folders by themselves, as the kernel does.

1. In the command: both paths; if `TO` is a folder, after following links, `TO/` and the last name of `FROM`. A `TO` that ends in `/` and isn't a folder: `ERROR_FILE_NOT_FOLDER`. Then it looks whether something is there.
2. Nothing there, or `-f`: `kshell_then(copy)`. Something there: from a script `/tmp/a.txt exists; cp -f replaces it`; from a person `kshell_then(ask)`, with `Replace /tmp/a.txt? y or n`; anything but `y`: `nothing was copied`. A folder there with something in it: the kernel refuses it whatever the answer, so its error comes without asking.
3. `copy`: one static `CopyProgress`, set to its first values, and `kshell_work` with the progress.
   - The line: `cp: 43%, 12.3 of 28.6 MB. Ctrl-C cancels`; while `total` is -1, `cp: counting`; `FINISHING`: `cp: finishing`.
   - `cancel`: `copy_cancel`; if it is false, the line says `too late to cancel` until the end.
   - `replace` is true only after `y` or `-f`. Something that appeared between the question and the copy is then the kernel's `ERROR_FILE_EXISTS`.
4. The end: `28.6 MB copied` or `moved`, `cancelled, nothing was copied`, or the error with the path that is likely its cause (`FROM` for "not found", else `TO`).

`mv` within one device is at once, and shows no line, since progress first shows after 200 ms. `mv` of the current folder: the commands after it say that it isn't there.

Many small files may leave the percentage still for 5 s, but not `done`, so the question about something stuck doesn't come; if the text must change for that, show KB under 10 MB.

Tab: paths for both words.

## Tests

- `test/pc/kshell-copy.c`: a file and a folder, copied and moved; into a folder, through a link to a folder; onto itself; `-f`; from a script, with something there; a full place; `/rom` as `FROM` of `mv`.
- `test/pc/kshell.c`, by a user: y, n and Esc; a copy slow enough to see its line and to cancel it (a file big enough, or a disk of the test that waits at each write): nothing is left.
- `make test-all`. On the Nano, by `scripts/pc-link.py --nano kshell "cp ..."`: 5 MB from the card to the card, once.

## Documents

`doc/user/kshell.md`: "Files and other resources". Code map.

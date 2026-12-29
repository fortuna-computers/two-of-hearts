# The PC tool: `ls`, `cp`, `rm` (3.6c1)

Goal: files between the PC and the computer from a terminal. After 3.5c3.

Decisions: `modules/kernel/pc-link.md` "Small choices of the tool's new commands and of the user tests (3.6c, 3.7b)".

## Commands

```sh
scripts/pc-link.py ls /sd                 # also with -l: type, size, date, marks
scripts/pc-link.py cp song.mp3 :/sd/      # ":" is a path of the computer
scripts/pc-link.py cp :/sd/song.mp3 .
scripts/pc-link.py cp -r photos :/sd/
scripts/pc-link.py cp :/sd/a :/tmp/a      # both there: the kernel copies
scripts/pc-link.py rm /tmp/a.txt          # -r for folders
```

- `ls` and `rm` only know the computer: the `:` is accepted and not needed. In `cp` at least one side has it, else status 2.
- `ls` takes any path that is a folder; of anything else it shows the one line. Folders end in `/`, links show `-> target`.
- `cp` into a folder that exists, or a path that ends in `/`, keeps the name. Several sources need a folder. An existing file is replaced, as in Unix. A folder is joined with one that exists.
- **Nobody sees half a file**: to the computer it is written as `NAME.copying` and then moved with `replace` (as `copy` does); to the PC the same, with `os.replace`. After an error or Ctrl-C it is removed.
- Between two paths of the computer, `file_copy` with `replace`. It doesn't join folders, so its error is shown for one that exists.
- A link is followed in both directions. What isn't a file, folder or link is skipped, with a line, and status 1 at the end.
- An executable's mark goes along both ways. The date isn't kept.
- A name that the PC or the card can't have: the error names the file, and the others go on.
- With a terminal, a line with the percentage and KB/s if it takes over 1 s.
- `rm` without `-r` of a folder is an error; `-r` removes from the inside out. `rm` of a missing file: status 1.

The code goes in `scripts/pc_link/file_commands.py`: `pc-link.py` already has over 400 lines and only gets the arguments.

## Tests

`test/pc/pc-link-tool.sh`, or a Python file beside it, with an emulator that has a card: each line above; `-r` with empty folders, 200 files and names with spaces; to `/rom`; the card fills up; Ctrl-C in the middle: no `.copying` left; `:` on neither side. On the Nano by hand: 1 MB to `/tmp` and back, compared.

## Documents

`doc/user/pc-link.md`: "Files". The first lines of the tool and its `--help`. Code map.

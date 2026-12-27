# The PC tool's commands (3.6a2)

Goal: `scripts/pc-link.py`, with which Andre and Claude look at a running emulator. After 3.6a1. The Nano comes with 3.5b.

Decisions: `modules/kernel/pc-link.md` "Small choices of the module and the tool".

```
scripts/pc-link.py [--dir FOLDER] log
scripts/pc-link.py [--dir FOLDER] show [PART[.VALUE]]
scripts/pc-link.py [--dir FOLDER] set PART.VALUE TEXT
scripts/pc-link.py [--dir FOLDER] do PART [ACTION [TEXT...]]
scripts/pc-link.py [--dir FOLDER] restart
```

- `--dir` as the emulator's, `~/.two-of-hearts` by default. Nobody there: "no emulator is running in FOLDER".
- `show`, `set` and `do` say what kshell's say (`doc/user/kshell.md`), with the same columns, without colors. All that they show comes in the structs of `introspection.h`. Programs go on running, which is the difference from kshell.
- `log`: the text as it comes, until Ctrl-C. No hello. When the emulator ends or restarts, it says so and waits for it to come back (it looks twice a second). After a crash it shows the report and goes on waiting.
- `restart`: runs the action of `pc-link`, waits until the computer answers again, at most 10 s.
- **A crash** during any other command: the report, and status 1.
- **Names of functions** in a crash report: on the PC, `static` ones appear only as an address; `addr2line -f -e` on the emulator's own file gives them. Do it in `scripts/pc_link/functions.py`, to which 3.5b adds the Nano's (`Functions` in `scripts/nano.py`).
- Status: 0; 1 for a refusal, a crash or no computer; 2 for wrong arguments. Errors go to the standard error output.

## Steps

1. The commands, each on top of `computer.py`; `functions.py`.
2. The test.
3. Documents: `doc/user/pc-link.md` (new: the commands, with examples; linked in `doc/user/README.md`), `emulator.md` points to it. The Code map. A line in CLAUDE.md's project notes, for Claude: how to look into a running emulator with it.

## Tests

`test/pc/pc-link-tool.sh`, in `SCRIPTS`, with an emulator in a temporary folder:
- `show`: a line for each part. `show sound`, `show sound.volume`; `set` and then `show`; a wrong value, part and action: status 1 and the reason.
- `do sound restart`; `do sound` lists its actions.
- `log` with an emulator that ends and is started again: it shows both. A second command while `log` runs is refused, with the number of the first.
- `restart` twice in a row.
- No emulator; an unknown command: status 2.

## Left open

- Kshell from a script: 3.6b.

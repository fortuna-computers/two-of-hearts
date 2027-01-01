# Init

The first program, `/rom/bin/init`. The kernel starts it when all the rest has started, and opens
[kshell](../user/kshell.md) if it ends, since nobody else looks after it. This is in `kernel/first-program.c`. The
program is in `programs/init/`: it opens [the terminal](../user/terminal.md) with [the shell](../user/shell.md), and again
each time that they end.

- [At the start](#at-the-start): the kernel's part
- [What the program does](#what-the-program-does)
- [The part init](#the-part-init)
- [Without it](#without-it)
- [Tests](#tests)
- [first-program.h](#first-programh)

## At the start

`kernel_main` calls `first_program_start` after the line `kernel: started`. A thread of its own, `init`, starts the
program and then ends. The program has no parent, no `env`, and the folder `/`.

| | The log | Kshell |
|---|---|---|
| No such file, or no [image](rom.md) | `init: none in this image` | |
| Another error | `init: ERROR: can't start: <why>` | `init can't start: <why>` |
| It ended by itself | `init: ended with result 3` | `init ended with result 3` |
| It crashed | the crash, and `init: crashed: log says why` | `init crashed: log says why` |
| Somebody ended it, such as with `kill` | `init: was stopped` | `init was stopped` |

Where the last column has a text, kshell opens with it [below its title](kernel-kshell.md#opening). After it closes
the computer goes on, without init.

Kshell doesn't open when the end was expected: after the action `stop`, or because the computer is stopping or
restarting. Nor when init ends while kshell is open.

A computer without init starts in the same way in the tests that have their own `kernel_main` or call `kernel_start`,
and after an [empty start](emulator.md#how-a-test-runs).

## What the program does

It sets `PATH=/rom/bin:/sd/bin` and `HOME=/home`. Then, again and again, it goes to the [home folder](#the-home-folder),
opens a program and waits for its end. What it opens inherits the folder and both variables.

**Which one** is the text `program` in [`/settings/init`](../user/settings.md#what-opens-at-the-start), read before each
opening. Without it, `/rom/bin/terminal /rom/bin/shell`, the default. The text is read as the shell
[reads a line](../user/shell.md#the-line), with the same quotes, but has only one program and its arguments, and the
program's path is full.

**What comes after an end:**

| The program | On the screen | The next one |
|---|---|---|
| ended with 0 | | at once |
| ended with another result | what it wrote itself | 2 s later |
| crashed | `terminal crashed, the log says why` | 2 s later |
| was stopped by somebody | `terminal was stopped` | 2 s later |
| can't be opened | `/sd/none: no such file or folder` | 2 s later |

**A fall** is an end less than 5 s after the opening, whatever the result, or a program that can't be opened. A longer life
starts the count again.

- After 3 falls in a row of the setting's program, init opens the default, and no longer looks at the setting. One is
  enough if there is no such file, or the setting can't be read.
- After 3 falls of the default it writes `Press a key to try again`, and waits. At a key, all begins again, with the
  setting too. If somebody else reads the keyboard, it tries each second to get it.
- If nothing of init's own says why, it writes `terminal ended 3 times in a row, right after it opened`, with the result
  if it isn't 0.

![screenshot: init gave up, and waits for a key](../user/img/start-failed.png)

**What it writes** goes in [`/dev/screen/text`](screen.md#devscreentext), below the cursor, with the text mode on, and in
the log. Without a screen, only in the log. The results are only in the log.

### The home folder

`/home` is a [link](resolver.md#links-for-ported-software) to `/sd/home`. Before each opening, so that a card that was put
in, taken out or changed counts:

1. With a card, init creates `/sd/home` if it is missing, and the log says `created /sd/home`.
2. Its folder becomes `/home`. If that fails, `/sd`, and if that fails too, `/`, which is what happens without a card.
   `HOME` is `/home` all the same.

With a card in, why the home can't be created or used, such as a read-only card or a file with the name `home`, goes
only to the log: `/sd/home: read-only`. It is written once, and again only if it changes. The program opens all the same,
and it doesn't count as a fall.

**At "stop"** it asks the same of its program, which 3 s later is ended by force. Then it turns the text mode off and ends
with 0. It never ends by itself, but for an error without which it can't work, such as in waiting: then its result is the
error.

## The part init

`show init` in kshell or `scripts/pc-link.py`:

- `running`: whether it runs.
- `number`: its number in `/proc`, or 0.

Its actions, as in `do init stop`:

- **`stop`** sends it "stop", and waits for its end. After 6 seconds it is ended by force, and the answer says so. If it
  still hasn't ended 2 seconds later, the error is `ERROR_TIME_LIMIT`. Without init it does nothing. Before the computer
  has come to starting init, it keeps it from starting.
- **`start`** starts it, if it isn't running. An error is the action's answer, and kshell doesn't open.

Two at once come one after the other. After `stop`, only `start` or a restart of the computer brings init back.

With kshell open the programs are paused. An init that reads its [signals](process.md#signals) can't answer then, so
`do init stop` typed there ends it by force.

## Without it

What needs the keyboard and the screen for itself, such as a [user test](pc-tool.md#user-tests) or a program that one
tries, can't share them with what init opens.

- In the emulator: [`--no-init`](emulator.md#options), or `make run NO_INIT=1`. `do init start` still works.
- On the Nano: `scripts/pc-link.py --nano do init stop`.

## Tests

- `test/pc/init.py`: the kernel's part, and the program when the terminal falls, with a setting that can't be read, with
  a program that doesn't stop, and the home folder with different cards. Each case has an emulator and an image of its own.
- `test/user/init.py`, on both: the shell, its folder and variables, the setting, and that nothing is left after
  `do init stop`.
- `test/kernel/init-program.c`: without a screen and without a card.

## first-program.h

```c fragment
void first_program_leave_out(void);
void first_program_start(void);
```

`first_program_leave_out` is for `--no-init`: before `first_program_start`, and then that starts nothing.

`first_program_start` returns at once. Only `kernel_main` calls it, once, after `kernel_start`.

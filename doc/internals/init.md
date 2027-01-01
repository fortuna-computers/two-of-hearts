# Init

The first program, `/rom/bin/init`. The kernel starts it when all the rest has started, and opens
[kshell](../user/kshell.md) if it ends, since nobody else looks after it. This is in `kernel/first-program.c`. The
program itself isn't built yet, so no image has it.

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

## first-program.h

```c fragment
void first_program_leave_out(void);
void first_program_start(void);
```

`first_program_leave_out` is for `--no-init`: before `first_program_start`, and then that starts nothing.

`first_program_start` returns at once. Only `kernel_main` calls it, once, after `kernel_start`.

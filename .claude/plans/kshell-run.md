# Kshell: `run`, `kill`, and commands that go on with keys (4.3b)

Goal: a command may ask, show its progress and wait for keys; `run` and `kill` are built with it or beside it. Needs nothing that isn't built.

Decisions: `modules/kernel/kshell.md` "The commands on resources (4.3)"; DECISIONS "Kshell can let the programs run for a while".

## After the command (`kshell.c`, `internal.h`)

A command runs in `kshell-work`, whose output shows only at its end, and only the thread `kshell` reads keys. So a command that needs keys leaves a second part for that thread:

```c
/* From a command: when it ends, `next` runs in kshell's own thread. It may read keys (view_wait_key),
 * use kshell_work, and print; it may call kshell_then again. */
void kshell_then(void (*next)(void));

/* The present command came from a script: nobody presses keys, and nothing may show but its output. */
bool kshell_from_script(void);

typedef struct {
    void (*show)(char *text, size_t size); /* how far it is, in one line */
    void (*cancel)(void);                  /* Ctrl-C */
} KshellProgress;

/* From `next`: runs it in the other thread, and waits. progress can be NULL. */
void kshell_work(void (*function)(void), const char *name, const KshellProgress *progress);

/* From `next`: asks in one line, and erases it. True only for "y". */
bool kshell_confirm(const char *question);
```

- For a person: what the command printed is shown first, the output is emptied, `next` runs, and what it prints is shown as any output (less mode included). For a script: the outputs are one, and the answer comes at the end.
- `kshell_work` is `run_in_other_thread` with the progress: every 200 ms the line is written again, cut to the width. The question about something stuck comes only if the progress text hasn't changed for 5 s. From a script no progress is shown, but it counts for that question in the same way. After the question goes away, the progress line comes back.
- `KEY_NEW_SCREEN` during any of these: `show_again`, then the line. `KEY_SCRIPT` in `kshell_confirm`: the script's line is read and dropped, as in the less mode, and the answer is no.
- `kshell_confirm` from a script is a mistake of the caller: false.

## Commands (`kshell/commands-programs.c`)

- **`run [MS]`**, 1 to 3,600,000; other numbers print the limits. Its `next`:
  1. shows `The programs are running. A key pauses them.`, empties the keys already typed, and calls `processes_resume`;
  2. looks for a key every 10 ms until one comes or the time is over. Any key pauses, also with a time, and is dropped. A script's key too: its line is read and dropped;
  3. `kshell_work(processes_pause, "pausing", NULL)`, erases the line, and prints `The programs ran for 2.003 s.`
  - From a script without `MS`: `run needs a time in a script`.
  - The screen, the keyboards, the log's console and the PC link stay as they are while kshell is open. What programs wrote to the log is in `log`.
  - Without programs it runs all the same: the kernel's modules may wait for one.
- **`kill NUMBER`**: `process_end`, then up to 1 s for it to leave `processes_list`: `12 ended`, or `12 is ending`. No such number: the text of `ps`. Paused programs end too (`process.c`; the test shows it). Not after a crash.

A program that draws straight to the screen must stay paused in `run`. None can yet, since kshell has the screen: 7.17 does it.

## Tests

- `test/pc/kshell-programs.c`: `run 200` with a program that counts, which stands still before and after; the time is right within 100 ms; a program that ends itself, or crashes, during the run; `kill` of a paused, a stuck and a sleeping program, twice, and of a wrong number.
- `test/pc/kshell.c`, by a user: `run` until a key, which isn't in the next line; keys typed before `run`; Ctrl-D as that key.
- `test/pc/kshell-script.c`: `run 200`, `run`, `run 0`; `run 6000` gets its answer without the question about something stuck (the wait isn't in the other thread). See how long `computer.kshell` in `scripts/pc_link/` waits for an answer, and say in `doc/user/pc-link.md` what a longer `run` needs.
- With test commands in the test's own table (`CommandTables`), or in `test/build` if the loop needs them: `kshell_confirm` with y, n, Esc, a script and a new screen; progress that moves for 7 s without a question; one that stops, with the question, `w`, and Ctrl-C.
- `make test-all`, `make test-threads`.

## Documents

`doc/user/kshell.md`: "Programs and threads" (`run`, `kill`), "When something is stuck", the list, and the opening text, which says that the programs are paused until `exit`. `doc/internals/kernel-kshell.md`: "A command that needs keys". Code map.

# Kshell's code

[Kshell](../user/kshell.md) is in `kshell/`, beside the kernel. It calls the kernel as any
other code does; the kernel only calls `kshell_init` and `kshell_ask_because`, and the platform `kshell_ask` and
`kshell_crashed`.

## Opening

```c fragment
void kshell_init(void); /* kshell/kshell.h */
void kshell_ask(void);  /* kernel/kernel.h */
void kshell_ask_because(const char *reason);
```

`kernel_start` calls `kshell_init` once, after `drivers_start`. It prepares the
[screen](#the-screen) and creates two threads, `kshell` and `kshell-work`, which sleep.

The platform calls `kshell_ask` when the user asks for kshell. It returns at once, and also
works in an interrupt. While kshell is open it does nothing. Before `kshell_init` it counts,
and kshell opens as soon as it can.

`kshell_ask_because` is for the kernel itself, as when [init](init.md) ends. It does the same, and the text, of which at most
127 bytes are copied, shows in yellow below the title, also when a new screen shows all again. Closing kshell forgets it.
Of two texts, the last one counts. It never waits for kshell, but it takes a lock: not from interrupts, and only after
`kshell_init`. While kshell is open nothing opens later, and the text shows only on a new screen. After a kernel crash it isn't
shown.

Then the thread `kshell`:

1. turns off the log's console ([`log_set_console`](kernel-log.md#log_set_console)), pauses the
   PC link ([`pc_link_pause`](pc-link.md#pc_link_pause-pc_link_resume)), since both read the
   same bytes, and asks the terminal for its size;
2. pauses the programs ([`processes_pause`](process.md#processes_pause));
3. [borrows](drivers.md#borrowing) the screen and the keyboards;
4. runs `check`, and [waits for a keyboard](#without-a-keyboard) if there is none; then reads lines and runs them, until a command calls `kshell_close`;
5. gives the screen and the keyboards back, turns the log's console on, and lets the programs
   and the PC link go on.

A command runs in `kshell-work`, while `kshell` waits, and so do Tab and steps 2, 3 and 5. After 5
seconds `kshell` [asks](../user/kshell.md#when-something-is-stuck) whether to go on waiting. A
command shows nothing by itself: its output
is kept, and shown when it ends.

### Without a keyboard

Before the first prompt `kshell_wait_keyboard`, in `commands-bluetooth.c`, looks every 200 ms, in `kshell-work`, for a
keyboard and at [`/dev/bluetooth/first_keyboard`](bluetooth.md#the-start-without-a-keyboard). It shows each new
[message](bluetooth.md#the-start-without-a-keyboard) in a line, until there is a keyboard, or nothing more to wait for: no
`/dev/bluetooth`, or the radio is off.

- If the search had ended (`done`), it sets `state` to `search`, but only after a second without a key. A script's first
  command comes sooner, and so doesn't begin a search, which could pair with somebody's keyboard.
- Any key ends the wait and is the first one of the line, `KEY_SCRIPT` too.

## After a kernel crash

```c fragment
void kshell_show_crash(void); /* kernel/kernel.h */
void kshell_crashed(void);
```

A platform that waits for a key before kshell, as the Nano, first calls `kshell_show_crash`: the title
with the reason, and `Press a key in the PC's terminal for kshell.`, only on the screen, and nothing on the cable. Without
a screen it does nothing. If it crashes, `kshell_crashed` leaves the screen alone.

`kshell_show_off` shows another message in the same way, without a crash: that the [power can be turned off](nano.md#turning-off).
The platform calls it with the other threads frozen and the driver of the screen still running.

The platform calls `kshell_crashed` once, after its report, with the other threads frozen. `crash.c` calls
[`parts_crashed`](parts.md#parts_crashed), takes the first screen whose driver starts the
[text mode](drivers.md#crash-calls-of-the-text-mode) with `crash_open_text`, and runs the same loop, in the
thread that crashed. `part_after_crash` is what tells the two ways apart:

- Commands run in this thread, and only those that say they work after a crash.
- Nothing takes a lock, allocates memory or sleeps: `kshell_wait` turns in a loop instead.
- Nothing is borrowed, and keys come only from the cable.

Kshell starts from zero, even if it was open, but keeps the history. It needs under 8 KB of
stack, which `test/kshell/stack.c` checks, since the crashed thread may have little left.

## Ending the OS

```c fragment
void kshell_be_alone(void); /* kshell/internal.h */
```

For a command that needs the computer for itself, such as [`format`](format.md). `alone.c` freezes the
other threads ([`threads_freeze`](platform.md#threads_freeze)), calls
[`parts_crashed`](parts.md#parts_crashed), and takes the first screen whose driver starts the
[text mode](drivers.md#crash-calls-of-the-text-mode) with `crash_open_text`. The screen is then empty. From there on
all is as after a crash, `part_after_crash` too, and the only way back is a restart.

- Only from the thread `kshell`, in what [`kshell_then`](#a-command-that-needs-keys) runs. From
  `kshell-work` it would freeze the thread that reads the keys.
- After a crash it does nothing.
- If kshell crashes afterwards, that is an ordinary crash: the report comes, and kshell opens again.

## Parts

```
bytes ----> cable.c ----+
                        +--> view.c --> kshell.c --> line.c, less.c
keys -----> keyboard.c -+                  |
                                           v
                                       command.c --> a command
                                                        | kshell_print
                                                        v
codes <---- cable.c <---+
                        +--- view.c <-- kshell.c <-- output.c
cells <---- display.c <-+
```

- `cable.c` turns the terminal's bytes into keys (`key.h`), with `cable-codes.c`, and text with colors into its
  codes. It uses [`console_read`](platform.md#console_read) and
  [`console_write`](platform.md#console_write). It drops the packets of the
  [PC link](pc-link.md#finding-packets-among-text) that arrive among the keys.
- `keyboard.c` borrows the keyboards and turns the movements of keys into keys. The events,
  which may come in an interrupt, go through a queue of 64. If one is lost, all held keys
  count as released. The names and characters come from [`input/key.h`](input.md#inputkeyh), with the layout that
  `input_layout` gives, asked for each key. Both use only constant tables and one atomic pointer, so kshell
  can type when the module `input` is stuck. The held keys, the locks and the repeats are kshell's own.
- `display.c` turns text into the grid of a screen in the [text mode](drivers.md#the-text-mode):
  rows, wrapping, scrolling and the cursor. It gives the driver at most 32 cells at a time. After a
  crash it uses the driver's crash calls. A character that the font, Fortuna 7x14
  ([`utilities/font.h`](utilities.md#utilitiesfonth)), doesn't have is `?`. A call that fails is
  logged once each time the screen is opened, but not `ERROR_GONE`, nor after a crash.
- `view.c` is the two places where kshell shows, the display and the cable, as one. It
  borrows the screen.
- `output.c` keeps the output: at most 128 KB, the platform's
  [`KSHELL_OUTPUT_SIZE`](platform.md#platform_limitsh). A byte from 0x10 to 0x1f in it is the color of
  what follows. `rows.c` divides such a text into the rows of the screen.
- `path.c` has the current folder, turns words into paths, and offers paths to Tab.
- `editor.c` is an editor of texts of at most 1 MB: what the keys do to the text, and its screen. It
  knows nothing of files: `commands-edit.c` opens, saves and closes them, in `kshell-work`. After a key it writes only the row that changed
  and the last one, unless more changed.
- `line.c`, `less.c`, `editor.c` and the parsers keep their state in structs, so tests use them alone.
- `line.c` and `cable-codes.c` are built into [the program `shell`](../user/shell.md) too, with a longer line and more
  earlier ones (`LINE_BYTES` and `KSHELL_HISTORY_LINES`, given in the `Makefile`), and with its own functions of `view.h`.
  So these files, and the headers that they include, use nothing of the kernel but `utilities/utf8.h`. So are `less.c`,
  `rows.c` and `editor.c`, which also allocates memory: in the program it gets `programs/shell/platform.h`, with `malloc`.

Local variables are small, and only what doesn't work after a crash allocates memory: the
commands on paths, the paths and keys of Tab, and the editor.

## Commands from a script

A program on the other end of the cable, or of the emulator's [link](emulator.md#the-link), can give
kshell a command and get the whole answer as plain text. It works after a crash too. The program
sends the byte `01`, the command and `\r`:

```
01 "show fs" 0d
```

and gets the command again and its output, between the bytes `02` and `03`:

```
0d 0a 02 "show fs" 0a   the lines of the output, each with 0a at its end   03 0a
```

- The output has no colors, no pages and no `\r`, and never one of these three bytes.
- An empty command gets `0d 0a 02 0a 03 0a`: a way to ask whether kshell is open.
- The answer comes when the command has ended, all at once. If that takes over 5 seconds, the
  [question](../user/kshell.md#when-something-is-stuck) comes before it.
- What doesn't fit in 255 bytes is dropped. The command in the answer shows it.
- Only the cable gets the answer: the screen doesn't show it, and the command isn't in the history.
  A line that a person is typing stays, and is shown again after the answer.
- In the less mode the line only leaves that mode, and gets no answer. The same while a command
  [waits for a key](#a-command-that-needs-keys). The [editor](../user/kshell.md#the-editor) stays open, and the line
  is dropped. It may also be lost in the
  first tenth of a second after kshell opens. So first send empty commands until one is answered.
- After the byte `01`, a second without a key gives the line up.

## The screen

| When | Who has it | What it shows |
|---|---|---|
| kshell closed | the module [`screen`](screen.md) | the text of programs or the picture; kshell's text until the module ends it |
| kshell open | kshell | kshell, in the text mode |

- `added_event` only notes the screen. The thread `kshell` opens the text mode when
  it opens, or when it next looks for a key, every 10 ms.
- A mode that is set stays. With none set, kshell sets the same as the module
  ([`screen_set_first_mode`](screen.md#screen_set_first_mode)).
- A screen that comes while kshell is open starts empty. `view_wait_key` then gives
  `KEY_NEW_SCREEN`, for which `kshell.c` and `less.c` show everything again.
- A lock is held while writing, and `removed_event` takes it, so the screen can't go
  away in the middle.
- Kshell gives the screen back with the text mode on: the module ends it with
  [`graphics_close_text`](drivers.md#graphics_close_text), or shows its own text. In a test without that
  module, kshell's text stays.
- If the text mode doesn't open, the log says why, and kshell shows only in the terminal.

## Adding a command

A command is a row of a table, in one of the `commands-` files:

```c fragment
static void run_heap(unsigned count, char **words)
{
    MemInfo info;

    mem_info(&info);
    kshell_print(COLOR_NORMAL, "%zu bytes free\n", info.free);
}

const KshellCommand memory_commands[] = {
    { "heap", "", "shows the memory", true, run_heap, NULL },
    { 0 },
};
```

A new table also goes in `kshell_commands`, in `command.c`. The fields, in order:

- The name.
- The arguments, as `help` shows them. They also say how many words the command accepts:
  `NAME` is one, `[NAME]` one or none, `BYTE...` one or more, `[BYTE...]` any number. With
  another number of words the command doesn't run, and its usage shows.
- A line of help.
- Whether it works after a crash. Then it must take no lock, allocate nothing and not sleep, and
  use [`mem_accessible`](platform.md#mem_accessible) before it follows an address.
- The function. `words` doesn't have the command's name.
- What Tab offers: a function that returns candidate number `n` for the last word, or NULL
  after the last one. NULL if there is nothing to offer. A candidate that ends in `.` or `/` is
  only the beginning of a word, so no space follows it. Who asks for number 0 goes on until NULL,
  so the function may keep something open meanwhile. It has the word without its quotes, and
  gives candidates without them: `command.c` puts them. It runs in `kshell-work`, or after a
  crash in the thread that crashed.

An error is printed too, with `COLOR_ERROR`.

A color is given by the name of what it means, never as a color: `COLOR_NORMAL`, `COLOR_TITLE`, `COLOR_DIM`,
`COLOR_ERROR`, `COLOR_GOOD` (works, done, connected), `COLOR_WARNING` (works, but deserves a look), `COLOR_NAME`
(what a line is about), `COLOR_PROMPT`, `COLOR_FOLDER`, `COLOR_LINK`, `COLOR_PROGRAM` (executable files),
`COLOR_DEVICE` (streams and blocks), `COLOR_DATABASE` and `COLOR_SOURCE` (who wrote a line of the log), all in
`internal.h`. Each change of color takes a byte of the output. A column is padded in the same `kshell_print` as its
text, or with a `%*s` of its own.

The lines of the log go to the output through `kshell_print_log(log_read)`, which colors their time, their part and
their errors. It allocates nothing: the text is written at the end of the output's free room, and moved from there line
by line, with the colors between. It takes at most half of that room.

A command that takes a path gets the whole one with `path_of`, which prints the error by itself, and
has `complete_path` for Tab:

```c fragment
static char path[PATH_BYTES]; /* 1 KB: not for the stack */

if (!path_of(words[0], path))
    return;
```

`path_type` tells what is there, `path_split` finds the folder that it is in, and `path_print_error` prints an
error with the path (`path_print_bad_text` that of a file that isn't valid TOML or JSON). A command that
takes something away, such as a message of a stream, asks `output_room` first whether it still fits in
the output.

The commands on drivers and modules, in `commands-parts.c`, know none of them: they use the
tables of [parts](parts.md), so a new value or action appears by itself.

## A command that needs keys

A command runs in `kshell-work`, where it can't read keys, and its output shows only at its end. One
that asks something, or takes long, leaves the rest of its work to the thread `kshell`:

```c fragment
static void erase(void); /* the long work: sets erased, looks at stop */

static void show_erased(char *text, size_t size)
{
    snprintf(text, size, "%u of %u blocks erased", atomic_load(&erased), blocks);
}

static void cancel(void)
{
    atomic_store(&stop, true);
}

static void ask_and_erase(void)
{
    static const KshellProgress progress = { show_erased, cancel, .esc_cancels = false };

    if (kshell_confirm("Erase all? y or n"))
        kshell_work(erase, "erasing", &progress);
}

static void run_erase(unsigned count, char **words)
{
    kshell_then(ask_and_erase);
}
```

- **`kshell_then(next)`**, in the command: when it ends, what it printed is shown, and `next` runs in
  the thread `kshell`. What `next` prints is shown at its end, in the less mode if it is long. It may
  call `kshell_then` again. It must not wait for anything that may be stuck: that goes in
  `kshell_work`. It works after a crash too.
- **`kshell_work(function, name, progress)`** runs the function in `kshell-work`, and waits. Every
  200 ms it calls `show`, and shows that line. The
  [question](../user/kshell.md#when-something-is-stuck) about something stuck, with `name`, comes
  only if the line hasn't changed for 5 seconds. Ctrl-C calls `cancel`, and so does Esc with `esc_cancels`; the function must then end by
  itself. Both are called in the other thread than the function's. `progress` can be NULL. Not after a crash.
- **`kshell_confirm(question)`** asks in one line, and erases it. True only for the key `y`. Keys
  typed before the question don't count.
- **`kshell_confirm_word(question, word)`** asks for a line, which stays on the screen. True only for
  exactly this word and Enter. Ctrl-C and Ctrl-D are a no.
- **`kshell_ask_line(question, answer, hidden)`** reads a line, such as a name, and erases it and the question. With
  `hidden`, each character shows as `*`, for a password; the caller clears it from the memory after its use. It isn't in
  the history. False: Esc or Ctrl-C.
- **`kshell_show_line(text)`** shows a line in place of the present one, and `""` erases it.
- **`kshell_drop_keys()`** forgets what was typed until now.
- **`kshell_wait_key()`** waits for the next key, or for `KEY_NEW_SCREEN`, after which all must be shown again. A
  script's command that comes meanwhile is dropped, without an answer.
- **`kshell_key_pressed(text)`** says whether a key was pressed since, and drops it. It never waits.
  `text` is the line to show again if the screen starts again. **`kshell_look_key(&key, text)`** is the same, and gives
  the key.
- **`kshell_show_again()`** shows the title and the last output, after `KEY_NEW_SCREEN`.

To show something in the middle of `next`, as `pair` does with its list: `output_clear`, `kshell_print`,
`output_finish`, and `text_show` of `output_text`. Clear it before `next` ends, or it is shown twice.

All but `kshell_then` are only for `next`. Lines are cut to the width of the screen.

For a [script](#commands-from-a-script) no line shows, and the outputs of all the parts are one
answer. `kshell_confirm`, `kshell_confirm_word` and `kshell_ask_line` are then false: a command must look at **`kshell_from_script()`** before, and
refuse, or do without the question. If a script's command arrives while kshell waits for a key, it
counts as a key, or as "no", and gets no answer.

## Adding a check

`check` goes through the table `checks`, in `check.c`. Each function prints what it finds, a
line for each thing, and returns whether there was anything. What looks wrong in one part is
in [`part_problems`](parts.md#part_problems), not here.

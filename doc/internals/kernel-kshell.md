# Kshell's code

[Kshell](../user/kshell.md) is in `kshell/`, beside the kernel. It calls the kernel as any
other code does; the kernel only calls `kshell_init`, and the platform `kshell_ask`.

## Opening

```c fragment
void kshell_init(void); /* kshell/kshell.h */
void kshell_ask(void);  /* kernel/kernel.h */
```

`kernel_main` calls `kshell_init` once, after `drivers_start`. It creates two threads,
`kshell` and `kshell-work`, which sleep.

The platform calls `kshell_ask` when the user asks for kshell. It returns at once, and also
works in an interrupt. While kshell is open it does nothing. Before `kshell_init` it counts,
and kshell opens as soon as it can.

Then the thread `kshell`:

1. pauses the programs ([`programs_pause`](kernel-programs.md#programs_pause));
2. turns off the log's console ([`log_set_console`](kernel-log.md#log_set_console));
3. asks the terminal for its size;
4. reads lines and runs them, until a command calls `kshell_close`;
5. turns the log's console on, and lets the programs go on.

A command runs in `kshell-work`, while `kshell` waits. It shows nothing by itself: its output
is kept, and shown when it ends.

## Parts

```
bytes --> cable.c --> view.c --> kshell.c --> line.c, less.c
          (keys)     (keys)         |
                                    v
                                command.c --> a command
                                                 | kshell_print
                                                 v
codes <-- cable.c <-- view.c <-- kshell.c <-- output.c
```

- `cable.c` turns the terminal's bytes into keys (`key.h`), and text with colors into its
  codes. It uses [`console_read`](platform.md#console_read) and
  [`console_write`](platform.md#console_write).
- `view.c` is all the places where kshell shows, as one. Now there is only the cable.
- `output.c` keeps the output: at most 128 KB. A byte from 0x10 to 0x1f in it is the color of
  what follows.
- `line.c`, `less.c` and the parsers keep their state in structs, so tests use them alone.

Nothing in it allocates memory, and local variables are small.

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
- Whether it works after a crash. Nothing uses it yet.
- The function. `words` doesn't have the command's name.
- What Tab offers: a function that returns candidate number `n` for the last word, or NULL
  after the last one. NULL if there is nothing to offer.

An error is printed too, with `COLOR_ERROR`.

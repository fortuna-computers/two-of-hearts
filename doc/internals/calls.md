# Kernel calls

How a program asks the kernel for something: by number, through the gate.

## The gate

A program has only one way into the kernel, the **gate**: one entry that takes the number of a
call and six values, and gives one value back. Everything else a program knows, such as the
functions of its library, is built on it.

```
program:   log_text("hi", 2)
             kernel_call(3, address, 2, 0, 0, 0, 0)
gate:      ------------------------------------------
kernel:    call_handle -> call 3 -> call_log
```

On the emulator, the gate is a function whose address the program receives when it starts, so
a call is a direct one. On the board, with [memory protection](nano.md#memory-protection), the
function that it receives makes a trap: an instruction that makes the processor switch to the kernel. A trap carries only values, which is why calls
have numbers and not names.

The call runs in the program's own thread. See [code_run](platform.md#code_run) for the
platform's part.

## The numbers

They are in `kernel/calls.h`, which programs include too. A number is never used again for
another call. Until the SDK exists, they may still change; from then on they are permanent,
since programs already compiled have them inside.

| Number | Name | What it does |
|---|---|---|
| 1 | [exit](#call-1-exit) | ends the program |
| 2 | [sleep](#call-2-sleep) | waits |
| 3 | [log](#call-3-log) | writes a line in the log |
| 4 | [introspect](#call-4-introspect) | looks into a driver or module, only for debugging |

An unknown number ends the program as a crash, with the number in the log:

```
3.120 program: ERROR: hello (3) crashed: unknown call 77
```

## Addresses

The kernel checks every address that a program gives it, with its size, before touching it:
all the bytes must be in the program's variables, its constants (only for reading) or its
stack. If they aren't, the call does nothing more, and the program ends as a crash:

```
3.120 program: ERROR: hello (3) crashed: bad address 0x8 in call 3 (log)
```

With size 0, any address is good.

## Stopping a program

A program can be stopped at any moment, but a call always ends first, so that it never leaves
something of the kernel half done or locked. A call that waits would delay the stop, so each
one follows this rule: **in its loop, it checks whether the program is ending, and if so it
returns at once**. The stop wakes the thread, so the check comes soon. What such a call
returns doesn't matter, because the program doesn't run again.

## Adding a call

1. Its number in `kernel/calls.h`: the next one.
2. A function in `kernel/process/calls.c`, and its line in the table there. It checks addresses with
   `process_memory_ok`, and if it waits, `process->ending` in the loop.
3. Its line in the table of this page, and a section.

`make test` fails if the numbers or names of `calls.h` and of this page aren't the same.

## Call 1: exit

Ends the program, from any function. The same as returning from `main`.

- Arguments: the result, an `int`.
- Result: never returns.
- Errors: none.

## Call 2: sleep

Waits. It may take longer than asked, never less.

- Arguments: the time in milliseconds, 32 bits without a sign. The largest value, `FOREVER`,
  waits until the program is stopped.
- Result: 0.
- Errors: none.

## Call 3: log

Writes a line in the [kernel's log](kernel-log.md), with the program's name as the part that
is talking. Temporary: `/dev/log` will replace it.

- Arguments: the text's address and its size in bytes. No zero is needed at the end; if there
  is one inside, the text ends there.
- Result: 0.
- Errors: a bad address ends the program.

As every line of the log, it is cut at 256 bytes, name included, and its control characters
become `?`.

## Call 4: introspect

Describes a driver or kernel module, changes one of its values or runs one of its actions.
Only for introspection and debugging, not for regular use. The structs, the operations and all
the rules are in [Introspection](introspection.md).

- Arguments: the version of the structs, the operation, the request's address and size, the
  answer's address and size.
- Result: an [`Error`](drivers.md#errors), `OK` if it worked.
- Errors: a bad address ends the program. All else is told in the result, also another
  version, so that the program can say what is wrong.

If a program is stopped while it runs an action, it ends when the action does.

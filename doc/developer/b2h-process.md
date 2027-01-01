# b2h-process.h

Starting other programs, joining them with pipes, waiting for them, and stopping or pausing them
(`library/base2h/process.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`: [how a program is linked](README.md#building-it). A program is known by its number, the one of its
folder in [`/proc`](../internals/process.md#in-proc). Any thread may use these functions.

- [Functions](#functions)
- [Waiting for the children](#waiting-for-the-children)
- [Example](#example)

## Functions

- [b2h_process_start](#b2h_process_start)
- [b2h_pipe_create](#b2h_pipe_create)
- [b2h_process_wait](#b2h_process_wait), [b2h_process_wait_change](#b2h_process_wait_change)
- [b2h_process_add_child](#b2h_process_add_child)
- [b2h_process_stop, _end](#b2h_process_stop-_end)
- [b2h_process_pause, _continue](#b2h_process_pause-_continue)

## b2h_process_start

### Synopsis

```c fragment
Error b2h_process_start(const char *path, const char **args,
                        Stream *input, Stream *output, Stream *error,
                        int *number);
```

### Description

Starts the program in the file `path`, and doesn't wait for its end. It gets the [variables](b2h-program.md#the-variables)
and the [current folder](b2h-program.md#the-current-folder) of this program, as they are now.

### Parameters

- `path`: a full path. [`b2h_program_full_path`](b2h-program.md#b2h_program_full_path) makes one.
- `args`: ends with NULL. The first is the program's name, as in `main`. NULL: only the last name of `path`.
- `input`, `output`, `error`: what the new program finds as its own. NULL: those that this program was given, if it was.
  Nothing else that is open here goes to it. They stay open here too: close your own if you don't need them any more.
- `number`: receives its number. It can be NULL.

### Return value

`OK`, or the errors of [starting a program](../internals/process.md#process_start_from), such as
`ERROR_FILE_NOT_FOUND`, `ERROR_NOT_A_PROGRAM` or `ERROR_NO_LIBRARY`.

## b2h_pipe_create

### Synopsis

```c fragment
Error b2h_pipe_create(Stream **read_end, Stream **write_end);
```

### Description

Creates a pipe: what is written in one end is read in the other. It has no name, and goes away when both ends are closed.

**Close your own ends** once the programs have theirs. The reader gets `ERROR_STREAM_END` only when nobody has the write
end open any more, and the program that created the pipe counts too. See the [example](#example).

### Return value

`OK`, or `ERROR_NO_MEMORY`. After an error both are NULL.

## Waiting for the children

The programs that this one started with `b2h_process_start` are its children, and those that it
[added](#b2h_process_add_child). Each end is given once, to one thread, whether it comes before or
during the wait. So a child that nobody waits for leaves a few bytes in this program until it ends.

- **"stop" while it waits ends this program**, as it does to one that doesn't wait, so Ctrl-C works. It is not so once the
  program [reads its signals](b2h-signal.md#b2h_signal_read): then the "stop" is kept for it, and the wait goes on.
- **With a [function for the signals](b2h-signal.md#b2h_signal_on)**, a wait of the main thread ends with
  `ERROR_INTERRUPTED` when a signal came that isn't what it waits for, also the end of another child. Waits of other
  threads go on. Inside the function, a wait only looks.
- After its first wait, a program that is busy with something else sees "stop" only at the next wait.
- Several threads may wait, for the same child or for others. If two wait for the same one, the second gets
  `ERROR_NOT_FOUND`.
- The library reads the program's `signals`. Don't open that stream by yourself, or messages get lost.

## b2h_process_wait

### Synopsis

```c fragment
typedef enum { B2H_FINISHED, B2H_CRASHED, B2H_STOPPED } B2hEndHow;

typedef struct {
    int number;
    B2hEndHow how;
    int result;
} B2hEnd;

Error b2h_process_wait(int number, B2hEnd *end, uint32_t limit_ms);
```

### Description

Waits until a child has ended. Pauses don't count.

### Parameters

- `number`: the child's, or 0 for any. With 0 they come in the order in which they ended.
- `end`: which one, how, and its result, which is 0 unless it is `B2H_FINISHED`. It can be NULL.
- `limit_ms`: 0 only looks. `FOREVER` has no limit.

### Return value

- `OK`
- `ERROR_TIME_LIMIT`: it hasn't ended.
- `ERROR_NOT_FOUND`: this isn't a child, or its end was already given. With 0: there is no child.
- `ERROR_INTERRUPTED`: the [function for the signals](b2h-signal.md#b2h_signal_on) ran. Never with a limit of 0.

### Notes

For a moment after its end was given, the number may still be in `/proc`.

## b2h_process_wait_change

### Synopsis

```c fragment
typedef enum { B2H_CHILD_ENDED, B2H_CHILD_PAUSED, B2H_CHILD_CONTINUED } B2hChangeType;

typedef struct {
    B2hChangeType type;
    B2hEnd end;
} B2hChange;

Error b2h_process_wait_change(int number, B2hChange *change,
                              uint32_t limit_ms);
```

### Description

As `b2h_process_wait`, but also returns when a child was paused or continued, by whomever. In `end`, `number` is always
filled in, and the rest only if it ended. If several things happened to one child since the last time, only the last is given.

## b2h_process_add_child

### Synopsis

```c fragment
Error b2h_process_add_child(int number);
```

### Description

Makes a child of a program that this one started with the [kernel's own call](../internals/process.md#process_start_from), so
that the two functions above wait for it as for any other. Call it once, right after the start. It may have ended
already: its end isn't lost.

It is for libraries that start programs in their own way. What `b2h_process_start` started is a child already.

### Return value

- `OK`
- `ERROR_BAD_REQUEST`: a number under 1, or it is a child already.
- `ERROR_NO_MEMORY`

### Notes

- Until it is added, a wait for any child passes over it. A wait for its own number gives its end, and then it must not
  be added any more.
- Of the programs that end before they are added, the library has room for 16 at once; the end of a further one may be lost,
  which the log says.
- It doesn't check that this program started it. The end of another program never comes.

## b2h_process_stop, _end

### Synopsis

```c fragment
Error b2h_process_stop(int number);
Error b2h_process_end(int number);
```

### Description

`b2h_process_stop` asks: it sends "stop", which ends a program at once, unless it
[reads its signals](b2h-signal.md). `b2h_process_end` ends it by force, and what it didn't save is lost. Neither waits for the
end, and both work on any program, not only children.

### Return value

`OK`. `ERROR_FILE_NOT_FOUND` or `ERROR_GONE`: no such program any more. `ERROR_BAD_REQUEST`: a number under 1. Of
`b2h_process_stop` also `ERROR_TIME_LIMIT`: too many signals wait there.

## b2h_process_pause, _continue

### Synopsis

```c fragment
Error b2h_process_pause(int number);
Error b2h_process_continue(int number);
```

### Description

[Pauses](../internals/process.md#pausing-one) a program where it is, with all its threads, and lets it go on. If it is
already so, it is `OK` too. The other errors are those of `b2h_process_end`.

## Example

`list | count`, and then how each ended:

```c fragment
Stream *read, *write;
B2hEnd end;

if (b2h_pipe_create(&read, &write) != OK)
    return 1;
b2h_process_start("/sd/list.prog", NULL, NULL, write, NULL, NULL);
b2h_process_start("/sd/count.prog", NULL, read, NULL, NULL, NULL);
res2h_stream_close(read);
res2h_stream_close(write); /* or count would wait forever */
while (b2h_process_wait(0, &end, FOREVER) == OK)
    if (end.how == B2H_CRASHED)
        ...
```

`test/programs/try-process.c` is a whole one.

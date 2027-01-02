# pty.h

A pty is what is between a terminal and the programs in it (`kernel/pty.h`): a folder with two streams and their
settings. The terminal writes keys in `input` and shows what it reads in `output`. The kernel does the rest: the
echo, editing a line, Ctrl-C and Ctrl-D. So a program that reads a line gets it finished, and can know nothing of keys.

```
terminal                     /proc/7/shared/pty1                  program
  a key          -- write -->    input      -- read -->   a line
  the screen     <-- read --     output     <-- write --  text
                                   ^ echo of the keys
  the new size   -------->      settings    <--------     keys, not lines
```

- [Creating](#creating)
- [Example](#example)
- [settings](#settings)
- [input](#input)
- [output](#output)
- [Who ends when](#who-ends-when)
- [Errors](#errors)
- [Functions](#functions)
- [Inside](#inside)

## Creating

In `/shared`, or in the [`shared`](ipc.md#those-of-a-program-or-thread) of a program or thread, as
[anything else there](ipc.md#creating):

```c fragment
db_set_empty(shared, "pty1", DB_OBJECT);
db_set_text(shared, "pty1/type", "pty");
db_set_int(shared, "pty1/columns", 135);
db_set_int(shared, "pty1/rows", 36);
db_flush(shared);
```

- `columns` and `rows` are required, from 1 to 1,000.
- It makes the folder `pty1` with `input`, `output` and `settings`, or nothing. It takes about 10 KB, all of it now,
  and [`MEMORY_KEPT_FREE`](platform.md#platform_limitsh) stays free.
- Its folder tells the type `folder`, as any other. `columns` and `rows` are only in its `settings`.
- Nothing can be created, moved or removed inside it. Removing the pty removes the three, though another folder
  must be empty. It can be moved as a folder; with `replace`, only into the place of another pty.

## Example

The terminal, which has created the pty and started the program with `input` and `output`:

```c fragment
stream_open("/proc/7/shared/pty1/input", OPEN_WRITE, &keys, 0);
stream_open("/proc/7/shared/pty1/output", OPEN_READ, &screen, 0);
stream_write(keys, "lx\x7fs\r", 5, NULL, 0); /* l, x, Backspace, s, Enter */
stream_read(screen, text, sizeof text, &size, FOREVER); /* "lx\b \bs\r\n" */
```

The program, which could be a shell that reads lines:

```c fragment
stream_read(input, line, sizeof line, &size, FOREVER); /* "ls\n" */
stream_write(output, "a.txt\n", 6, NULL, FOREVER);     /* the terminal reads "a.txt\r\n" */
```

## settings

A [database](database.md), for everybody with the path. The terminal changes the size; a shell, the rest.

| Key | Type | At the start | |
|---|---|---|---|
| `columns`, `rows` | int | as created | the size of the terminal, 1 to 1,000 |
| `echo` | bool | true | what is typed goes to `output` |
| `lines` | bool | true | whole lines, with editing. false: each key at once |
| `foreground` | list of int | empty | the programs in front, by number, at most 16: they get "stop" at Ctrl-C, and `resized` |
| `ctrl_c_as_key` | bool | false | Ctrl-C is a key like the others, whoever is in `foreground` |
| `newlines` | bool | true | in `output`, `\n` becomes `\r\n` |

- A flush is all or nothing, and counts from the next byte on.
- There can be no other key, and only the items of `foreground` can be removed or moved.
- **A new size**: each program in `foreground` that has opened its [`signals`](process.md#signals) gets `resized`, once for
  both numbers, when the new size can already be read here. Who changed it gets it too. A flush that leaves both as they
  were tells nobody.
- A program that isn't in front hears of a new size by [subscribing](database.md#hearing-of-changes) to `columns` and
  `rows`.

## input

What is written are keys, as an xterm sends them: Enter is `\r`, and an arrow is some bytes that begin with Esc. What
is read is for the program. It holds 4,096 bytes: what nobody read yet and, after it, the line that is being typed.

**A write never waits** for room, only for its turn if somebody else is writing, and always takes all. A byte without room is dropped, and has no echo. The last place is kept
for Enter, so a line of more than 4,095 bytes is cut but can still be finished. A write may end in the middle of a
character.

With `lines`:

| Byte | Key | |
|---|---|---|
| `\r`, `\n` | Enter | finishes the line, with `\n` |
| 0x7F, 0x08 | Backspace | removes the last character of the line, with all its bytes |
| 0x15 | Ctrl-U | removes the line |
| 0x17 | Ctrl-W | removes the spaces and tabs at the end, and the word before them |
| 0x04 | Ctrl-D | in an empty line, marks the end here; otherwise finishes the line, without `\n` |
| others | | go into the line |

Without `lines` each byte can be read at once, unchanged.

**Ctrl-C** (byte 3), with or without `lines`, if `foreground` isn't empty and `ctrl_c_as_key` is false:

1. What wasn't read is thrown away, with the line and the marks of Ctrl-D.
2. `^C` and a new line go to `output`, if `echo` is true.
3. Each program of `foreground` gets ["stop"](process.md#signals), as from [`process_tell`](process.md#process_tell). One
   that has ended already is no error.

Otherwise it is a byte like the others.

**Reading** gives only what is finished:

- With `lines`, one read gives at most one line, so what comes after it stays for the next program. If the line doesn't
  fit, the next read gives the rest.
- At a mark of Ctrl-D the read is `ERROR_STREAM_END`, once. The next one goes on after it. `stream_wait` says that it is
  ready there, and doesn't take the mark.
- When `lines` changes, what was typed until then is finished as it is, and ends there.

**The echo**, with `echo`:

| Typed | In `output` |
|---|---|
| a new line | `\r\n` |
| a tab | one space |
| another control character | `^` and a letter, such as `^[` for Esc; Ctrl-D has none |
| the rest | as it is |
| a character is removed | `\b \b` for each column: 2 for one with `^`, 1 for all others |

- Without `lines`, Enter is the byte `\r`, so its echo is `^M`.
- A wide character, such as a Chinese one, takes two columns but is erased as one, so half of it stays on the screen.
- If `output` has no room for an echo, it is lost.

## output

A stream of bytes that holds 4,096. What the programs write and the echo are read in the order in which they came.

- A write waits for room, as in any [stream](stream.md#stream_write).
- With `newlines` each `\n` takes two places, and never goes in by half. `*written` counts only the program's bytes.
- With `newlines`, `stream_wait` says that there is room when there are two places.

## Who ends when

| | Removed by hand | Its owner ends |
|---|---|---|
| `input`, `output` | go on | `ERROR_GONE`, also for who is waiting; what wasn't read is lost |
| `settings` | go on, until the last user | the same |

The memory is freed when nobody has any of the three open.

## Errors

| Error | |
|---|---|
| `ERROR_BAD_REQUEST` | creating: no `columns` or `rows`, or out of range. `settings`: another type, out of range, or more than 16 in `foreground` |
| `ERROR_NOT_SUPPORTED` | a change inside the folder; a key of `settings` that is new, removed or moved; a pty outside a `shared`, as in `/tmp` |
| `ERROR_FILE_EXISTS` | a pty in the place of an ordinary folder, or the other way around |
| `ERROR_STREAM_END` | `input`: Ctrl-D, once |
| `ERROR_GONE` | the owner ended |
| `ERROR_NO_MEMORY` | too little would be left |

## Functions

Only for [ipc](ipc.md), which gives a pty its name and its owner.

### pty_create

```c fragment
Error pty_create(int columns, int rows, Pty **pty);
```

Takes all the memory. The numbers must be right already. After an error `*pty` is NULL.

### pty_piece

```c fragment
typedef enum { PTY_INPUT, PTY_OUTPUT, PTY_SETTINGS, PTY_PIECES } PtyPiece;

Resource *pty_piece(Pty *pty, PtyPiece piece);
```

The [resource](resolver.md#resource) of one of the three. `PTY_PIECES` is how many there are.

### pty_use

```c fragment
void pty_use(Resource *piece);
```

The module's `open` calls it for the piece that it is about to give, under the lock that it holds for `pty_remove` too. After it,
`open` must succeed.

### pty_remove

```c fragment
void pty_remove(Pty *pty, bool gone);
```

Nobody finds the pty any more, and the module can't use it again. `gone`: its owner ended, so the two streams are
`ERROR_GONE`. Every pty needs it, once.

## Inside

- Each stream is a ring of bytes, and a place in it is the count of all bytes put in before. `input` has three places: the oldest
  byte, the end of what is finished, and the end of the line being typed.
- Two bits go with each byte of `input`: a line ends after it, and it isn't a byte but a mark of Ctrl-D.
- One lock covers the streams, and is taken inside that of `ipc`. The values have their own, and each flush copies
  them to where the streams look.
- "stop" is sent without locks, in the thread that types: it may end a program, even the one that is writing, and
  that program's `shared` goes with it. `resized` is sent without the pty's lock, in the thread that flushes, by
  [`process_tell_listener`](process.md#process_tell_listener).

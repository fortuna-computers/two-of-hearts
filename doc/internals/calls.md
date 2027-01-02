# Kernel calls

How a program asks the kernel for something: by number, through the gate.

## The gate

A program has only one way into the kernel, the **gate**: one entry that takes the number of a
call and six values, and gives one value back. Everything else a program knows, such as the
functions of its library, is built on it.

```
program:   stream_close(stream)
             kernel_call(7, stream, 0, 0, 0, 0, 0)
gate:      ------------------------------------------
kernel:    call_handle -> call 7 -> call_stream_close
```

On the emulator, the gate is a function whose address the program receives when it starts, so
a call is a direct one. On the board, with [memory protection](nano.md#memory-protection), the
function that it receives makes a trap: an instruction that makes the processor switch to the kernel. A trap carries only values, which is why calls
have numbers and not names.

The call runs in the thread of the program that made it. See [code_run](platform.md#code_run) for the
platform's part.

## The numbers

They are in `kernel/calls.h`, which programs include too, as they do `kernel/program-types.h`, with the types that the calls
use. Programs make them by [`res2h`](../developer/res2h.md). A number is never used again for
another call: 2 was `sleep`, now [res_wait](#call-36-res_wait), and 3 was `log`, now
a write to [`/dev/log`](system.md#devlog). Until the SDK exists, they may still change; from then on they are permanent,
since programs already compiled have them inside.

| Number | Name | What it does |
|---|---|---|
| 1 | [exit](#call-1-exit) | ends the program |
| 4 | [introspect](#call-4-introspect) | looks into a driver or module, only for debugging |
| 5 | [process_start](#call-5-process_start) | starts another program |
| 6 | [stream_open](#call-6-stream_open) | opens a path as a stream |
| 7 | [stream_close](#call-7-stream_close) | closes it |
| 8 | [stream_read](#call-8-stream_read) | reads what there is |
| 9 | [stream_read_from](#call-9-stream_read_from) | the same, and says who sent it |
| 10 | [stream_write](#call-10-stream_write) | writes all of it |
| 11 | [stream_move](#call-11-stream_move) | changes the position in a file |
| 12 | [process_register](#call-12-process_register) | gives the program a name in `/proc` |
| 13 | [get_inherited](#call-13-get_inherited) | gets what the parent gave, by its label |
| 14 | [db_open](#call-14-db_open) | opens a path as a database |
| 15 | [db_close](#call-15-db_close) | saves and closes it |
| 16 | [db_undo](#call-16-db_undo) | forgets the changes not saved |
| 17 | [db_get_type](#call-17-db_get_type) | says the type of a value |
| 18 | [db_get](#call-18-db_get) | reads a value |
| 19 | [db_get_comment](#call-19-db_get_comment) | reads a comment |
| 20 | [db_set](#call-20-db_set) | changes a value |
| 21 | [db_set_comment](#call-21-db_set_comment) | changes a comment |
| 22 | [db_remove](#call-22-db_remove) | removes a value |
| 23 | [db_move](#call-23-db_move) | renames or moves a value |
| 24 | [db_subscribe](#call-24-db_subscribe) | tells of changes |
| 25 | [db_keys_start](#call-25-db_keys_start) | begins to go through the values |
| 26 | [db_keys_next](#call-26-db_keys_next) | gives the next value |
| 27 | [db_keys_enter](#call-27-db_keys_enter) | goes into the last one given |
| 28 | [db_keys_end](#call-28-db_keys_end) | ends the listing |
| 29 | [block_open](#call-29-block_open) | opens a path as a block |
| 30 | [block_close](#call-30-block_close) | closes it |
| 31 | [block_read](#call-31-block_read) | reads at a position |
| 32 | [block_write](#call-32-block_write) | writes at a position |
| 33 | [block_size](#call-33-block_size) | says the size |
| 34 | [block_resize](#call-34-block_resize) | changes the size |
| 35 | [block_map](#call-35-block_map) | gives the contents as memory |
| 36 | [res_wait](#call-36-res_wait) | waits for several streams, or only sleeps |
| 37 | [res_flush](#call-37-res_flush) | saves now |
| 38 | [res_lock](#call-38-res_lock) | takes the lock of a resource |
| 39 | [res_unlock](#call-39-res_unlock) | gives it back |
| 40 | [res_info](#call-40-res_info) | says what is open |
| 41 | [block_from_stream](#call-41-block_from_stream) | gives a block of a file that is open as a stream |
| 42 | [memory_more](#call-42-memory_more) | gives more memory |
| 43 | [thread_start](#call-43-thread_start) | starts a thread |
| 44 | [thread_number](#call-44-thread_number) | says which thread this is |
| 45 | [process_replace](#call-45-process_replace) | turns into another program |
| 46 | [file_copy](#call-46-file_copy) | copies a file, link or folder |
| 47 | [file_move](#call-47-file_move) | moves it |
| 48 | [process_on_signal](#call-48-process_on_signal) | gives a function that runs on each message in `signals` |
| 49 | [res_give](#call-49-res_give) | gives something open to a program that already runs |

An unknown number ends the program as a crash, with the number in the log:

```
3.120 program: ERROR: hello (3) crashed: unknown call 77
```

## Addresses

The kernel checks every address that a program gives it, with its size, before touching it:
all the bytes must be in the program's variables, its constants (only for reading), its
stack or a block that it has [mapped](block.md#from-a-program). If they aren't, the call does nothing more, and the program ends as a crash:

```
3.120 program: ERROR: hello (3) crashed: bad address 0x8 in call 10 (stream_write)
```

With size 0, any address is good.

## Stopping a program

A program can be stopped at any moment, but a call always ends first, so that it never leaves
something of the kernel half done or locked. A call that waits would delay the stop, so each
one follows this rule: **in its loop, it checks whether the program is ending, and if so it
returns at once**. The stop wakes the thread, so the check comes soon. What such a call
returns doesn't matter, because the program doesn't run again.

The waits of the [resolver](stream.md#inside-waitsh) follow it by themselves. A [copy](#call-46-file_copy) is cancelled by
the end of its program, and first removes what it had made; one that is already removing the originals of a move goes on
until that is done.

This is a stop by force. A program that opens its [`signals`](process.md#signals) is first asked with "stop", and then
goes on, calls included, until it finishes by itself.

A program can also have [a function that interrupts it](#call-48-process_on_signal) when a message comes to its
`signals`. The function can't run in the middle of a call, so a call that waits follows a second rule: **in its loop, it
checks whether the function must run, and if so it returns `ERROR_INTERRUPTED`**. The message wakes the thread too.

| Interrupted | Not interrupted |
|---|---|
| calls 8, 9 and 10, of a stream that isn't a file | files, also a write that waits for its turn |
| [res_wait](#call-36-res_wait), also as a sleep, and [res_lock](#call-38-res_lock) | saving and closing |
| [stream_open](#call-6-stream_open) and [db_open](#call-14-db_open) of what takes long to open | `process_start` |
| [file_copy](#call-46-file_copy) and [file_move](#call-47-file_move), only by "stop" | every call of a further thread |

A call with a limit of 0 never says it. The kernel doesn't start a call again after the function: that is up to the
program.

## Adding a call

1. Its number in `kernel/calls.h`: the next one.
2. A function in `kernel/process/`, in the file of its group (`calls-streams.c`, `calls-databases.c`), and its line in
   the table of `calls.c`. What the program has open comes from `handle_begin` (`handles.h`). It checks addresses with
   `process_memory_ok`, and if it waits, in the loop `process_is_leaving` and `process_interrupt_waits`; what waits
   with [waits.h](stream.md#inside-waitsh) does both already. A struct or text with more
   addresses or sizes in it is copied first, with `copy_in` and `copy_text_in` (`program-memory.h`), and
   checked after: another thread of the program may change it meanwhile. What is only data, such as the bytes
   to write, is used where it is, without a copy.
3. Its line in the table of this page, and a section.

`make test` fails if the numbers or names of `calls.h` and of this page aren't the same.

## Call 1: exit

Ends the program, from any function. The same as returning from `main`.

- Arguments: the result, an `int`.
- Result: never returns.
- Errors: none.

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

## Call 5: process_start

Starts another program, from its file. The struct, what each field means and how the program is found
are in [process.h](process.md#process_start_from).

- Arguments: the address of a `ProcessDescription`, and of an `int` for the number of the new program.
- Result: an [`Error`](drivers.md#errors), those of `process_start_from`. The number is written only with
  `OK`, and always before the call returns, though the new program may have ended by then.
- Errors: a bad address ends the program and starts nothing: that of the struct, of the number, of any text,
  or of a list. A list or text that is too long is `ERROR_PROCESS_TOO_MANY_ARGS`; a path that is too long,
  `ERROR_FILE_BAD_NAME`; a label that is too long, `ERROR_BAD_REQUEST`.

If the program is stopped while the file is read, nothing starts.

## Call 6: stream_open

Opens what is at a path as a stream. What the calls 6 to 11 do is in [stream.h](stream.md#functions), and what is
different for a program in ["From a program"](stream.md#from-a-program).

- Arguments: the path's address, `how`, the address for the handle, the limit in milliseconds.
- Result: an [`Error`](drivers.md#errors), those of [`stream_open`](stream.md#stream_open), or `ERROR_NO_MEMORY`.
  After an error the handle is 0. `ERROR_INTERRUPTED`: [a message came](#call-48-process_on_signal) while it waited, and
  nothing is open.
- Something that [another program gave](ipc.md#giving-something-open) is taken, and its name goes away. `how` may not ask
  for more than the giver has: to write what it opened only to read is `ERROR_FILE_READ_ONLY`, and `OPEN_EMPTY` or
  `OPEN_END` `ERROR_NOT_SUPPORTED`. After an error it is still there.
- Errors: a bad address ends the program. That for the handle is looked at after opening, so a file may have been
  created or emptied. A path that is too long is `ERROR_FILE_BAD_NAME`.

## Call 7: stream_close

Closes it. The handle is wrong from then on, also after an error.

- Arguments: the handle.
- Result: an `Error`: `ERROR_BAD_REQUEST` for a handle that isn't open, or that of saving the text of a database.
- Errors: none.

## Call 8: stream_read

- Arguments: the handle, where to put the bytes, how many fit, the address for how many came or NULL, the limit in
  milliseconds.
- Result: an `Error`, those of [`stream_read`](stream.md#stream_read), or
  [`ERROR_INTERRUPTED`](#call-48-process_on_signal): nothing was read.
- Errors: a bad address ends the program. If it is that of the count, what was read is lost.

## Call 9: stream_read_from

It has more arguments than the gate carries, so they come in a struct, `StreamReadFrom` (`kernel/calls.h`).

- Arguments: the handle, the address of the struct.
- Result: an `Error`, those of [`stream_read_from`](stream.md#stream_read_from), or `ERROR_INTERRUPTED` as in call 8.
- Errors: a bad address ends the program: that of the struct, or one inside it. The sender's can be NULL.

## Call 10: stream_write

- Arguments: the handle, the bytes' address and how many they are, the address for how many went in or NULL, the
  limit in milliseconds.
- Result: an `Error`, those of [`stream_write`](stream.md#stream_write). If [a message](#call-48-process_on_signal)
  interrupts it:
  - before anything went in: `ERROR_INTERRUPTED`.
  - when a part is in: `OK`, and the count is less than what was given. With NULL for the count it is
    `ERROR_INTERRUPTED`, and the program can't know how much went in.
- Errors: a bad address ends the program. If it is that of the count, the bytes were written.

## Call 11: stream_move

- Arguments: the handle, the low 32 bits of the distance, its high 32 bits, from where (`MoveFrom`), the address for
  the position or NULL. The position has 64 bits.
- Result: an `Error`, those of [`stream_move`](stream.md#stream_move). The position is written only with `OK`.
- Errors: a bad address ends the program, after the move.

## Call 12: process_register

Gives the program a name, by which others find it in `/proc`. The rules of names are in
[process.h](process.md#registered-names).

- Arguments: the address of the name.
- Result: an [`Error`](drivers.md#errors).
  - `ERROR_FILE_BAD_NAME`: the name isn't a right one, or is too long.
  - `ERROR_FILE_EXISTS`: it is taken, also by this program, or one of the two would be inside the other.
  - `ERROR_NO_MEMORY`: also if the program has 16 names.
- Errors: a bad address ends the program.

## Call 13: get_inherited

Gets something that the program [inherited](process.md#what-a-program-inherits). One call for all types; the
library makes `get_inherited_stream`, `get_inherited_block` and `get_inherited_database` of it.

- Arguments: the type (`HandleType` in `kernel/calls.h`: 1 a stream, 2 a block, 3 a database), the label's address,
  the address for the handle.
- Result: an [`Error`](drivers.md#errors). After one the handle is 0.
  - `ERROR_NOT_FOUND`: nothing was given with this label, or the program has closed it.
  - `ERROR_WRONG_TYPE`: it is of another type.
  - `ERROR_BAD_REQUEST`: no such type.
- Errors: a bad address ends the program.

Asking again gives the same handle.

## Call 14: db_open

Opens what is at a path as a database. What the calls 14 to 28 do is in [database.h](database.md#databaseh), and what
is different for a program in ["From a program"](database.md#from-a-program). In all of them:

- The result is an [`Error`](drivers.md#errors), that of the function of the same name. A handle that isn't open, or
  is of another type, is `ERROR_BAD_REQUEST`.
- A key has at most 4,095 bytes. A longer one is `ERROR_BAD_REQUEST`.
- A bad address ends the program.
- A handle that is given back is 0 after an error.

This one:

- Arguments: the path's address, `how`, the address for the handle, that for the bad line or NULL, the limit in
  milliseconds.
- Result: also [`ERROR_INTERRUPTED`](#call-48-process_on_signal), while it waits for what takes long to open.
- What another program gave is taken, as in [stream_open](#call-6-stream_open).
- Errors: a bad address ends the program. Those for the handle and the line are looked at after opening, so a file may
  have been created. A path that is too long is `ERROR_FILE_BAD_NAME`.

## Call 15: db_close

Saves the changes and closes it. The handle is wrong from then on, also after an error.

- Arguments: the handle.
- Errors: that of saving; the changes are then lost.

## Call 16: db_undo

- Arguments: the handle.
- Errors: only that of a wrong handle.

## Call 17: db_get_type

- Arguments: the handle, the key's address, the address for the `DbType`.
- Errors: those of [`db_get_type`](database.md#db_get_int).

## Call 18: db_get

Reads a value of any simple type. The library makes of it `db_get_bool`, `db_get_int`, `db_get_decimal` and
`db_get_text`.

- Arguments: the handle, the key's address, the `DbType` wanted, where to put the value, and only for a text how many
  bytes fit and the address for how many it needs or NULL. The value is a `bool`, an `int64_t`, a `double`, or the text
  with its zero.
- Errors: those of [these functions](database.md#db_get_int), and `ERROR_BAD_REQUEST` for any other type. After an
  error nothing is written, except the size of a text that doesn't fit.

## Call 19: db_get_comment

- Arguments: the handle, the key's address, where to put the text, how many bytes fit, the address for how many it needs
  or NULL.
- Errors: those of [`db_get_comment`](database.md#db_get_int).

## Call 20: db_set

Changes a value, or creates it. The library makes of it `db_set_null`, `db_set_bool`, `db_set_int`,
`db_set_decimal`, `db_set_text` and `db_set_empty`.

- Arguments: the handle, the key's address, the `DbType`, and the address of the value. That isn't looked at for a null,
  a list or an object, which begin empty.
- Errors: those of [these functions](database.md#db_set_int). A text of more than 1 MB with its zero is
  `ERROR_BAD_REQUEST`. NULL as a text is a bad address.

## Call 21: db_set_comment

- Arguments: the handle, the key's address, the text's address, or NULL to remove the comment.
- Errors: those of [`db_set_comment`](database.md#db_set_int). A text of more than 1 MB is `ERROR_BAD_REQUEST`.

## Call 22: db_remove

- Arguments: the handle, the key's address.
- Errors: those of [`db_remove`](database.md#db_set_int).

## Call 23: db_move

- Arguments: the handle of the database that the value leaves, the key's address, the handle of the one it goes to, the
  new key's address, and whether it may replace another (0 or not). Both handles can be the same.
- Errors: those of [`db_move`](database.md#db_move).

## Call 24: db_subscribe

- Arguments: the handle, the key's address, the address for the handle of the stream, to be closed with
  [`stream_close`](#call-7-stream_close).
- Errors: those of [`db_subscribe`](database.md#db_subscribe).

## Call 25: db_keys_start

- Arguments: the handle, the address of the key to go through, the address for the handle of the listing.
- Errors: those of [`db_keys_start`](database.md#db_keys_start).

## Call 26: db_keys_next

- Arguments: the handle of the listing, where to put the name or NULL, how many bytes fit, the address of a `DbValue`,
  whose `text` and `text_size` say where a text may go.
- Errors: those of [`db_keys_next`](database.md#db_keys_next). A bad address inside the `DbValue` also ends the program.

## Call 27: db_keys_enter

- Arguments: the handle of the listing, the address for the handle of the new one.
- Errors: those of [`db_keys_enter`](database.md#db_keys_enter).

## Call 28: db_keys_end

- Arguments: the handle of the listing.
- Errors: only that of a wrong handle.

## Call 29: block_open

Opens what is at a path as a block. What the calls 29 to 35 do is in [block.h](block.md#functions), and what is
different for a program in ["From a program"](block.md#from-a-program). A position or size of 64 bits comes as two
values, the low 32 bits first, on both platforms.

- Arguments: the path's address, `how`, the address for the handle.
- Result: an [`Error`](drivers.md#errors), those of [`block_open`](block.md#block_open), or `ERROR_NO_MEMORY`. After
  an error the handle is 0.
- What another program gave is taken, as in [stream_open](#call-6-stream_open).
- Errors: a bad address ends the program. That for the handle is looked at after opening, so a file may have been
  created or emptied. A path that is too long is `ERROR_FILE_BAD_NAME`.

## Call 30: block_close

Closes it, and takes the memory of `block_map` from the program. The handle is wrong from then on, also after an
error.

- Arguments: the handle.
- Result: an `Error`: `ERROR_BAD_REQUEST` for a handle that isn't open or is of
  another type, or those of [`block_close`](block.md#block_close).
- Errors: none.

## Call 31: block_read

- Arguments: the handle, the position (two values), where to put the bytes, how many, the address for how many came
  or NULL.
- Result: an `Error`, those of [`block_read`](block.md#block_read).
- Errors: a bad address ends the program.

## Call 32: block_write

- Arguments: the handle, the position (two values), the bytes' address and how many they are, the address for how
  many went in or NULL.
- Result: an `Error`, those of [`block_write`](block.md#block_write).
- Errors: a bad address ends the program. If it is that of the count, the bytes were written.

## Call 33: block_size

- Arguments: the handle, the address for the size, which has 64 bits.
- Result: an `Error`. The size is written only with `OK`.
- Errors: a bad address ends the program.

## Call 34: block_resize

- Arguments: the handle, the size (two values).
- Result: an `Error`, those of [`block_resize`](block.md#block_resize).
- Errors: none.

## Call 35: block_map

- Arguments: the handle, the address for the memory's address.
- Result: an `Error`, those of [`block_map`](block.md#block_map). After one the address is NULL.
- Errors: a bad address ends the program.

## Call 36: res_wait

Waits until at least one of several streams is ready, and marks all that are, as
[`stream_wait`](stream.md#stream_wait). It takes nothing from them.

- Arguments: the address of the first `Wait` (`kernel/wait.h`), how many there are, `limit_ms`. With 0 of them it only
  sleeps: that long at least, or with `FOREVER` until the program is stopped.
- Result: an [`Error`](drivers.md#errors). `OK`: at least one is `ready`. After an error none is:
  - `ERROR_TIME_LIMIT`: also at the end of a sleep.
  - `ERROR_INTERRUPTED`: [a message came](#call-48-process_on_signal) meanwhile, also in a sleep.
  - `ERROR_BAD_REQUEST`: more than 64, or fewer than 0; a `wanted` that is neither `WAIT_READ` nor `WAIT_WRITE`; a handle
    that isn't open, or is of a listing of keys.
  - `ERROR_WRONG_TYPE`: one of them is a block or a database.
  - `ERROR_GONE`: another thread closed one of them. If a device went away, its stream is ready, and reading it says so.
- Errors: a bad address ends the program. All the `Wait`s must be memory that it may write.

## Call 37: res_flush

Saves a stream, block or database now: [`stream_flush`](stream.md#stream_flush), [`block_flush`](block.md#block_flush) or
[`db_flush`](database.md#db_flush).

- Arguments: the handle, the address for the line that isn't valid, an `int`, or NULL.
- Result: an `Error`, those of the function. The line is 0 unless it is `ERROR_BAD_TEXT`.
- Errors: a bad address ends the program, after saving.

## Call 38: res_lock

Takes [the lock](process.md#locks) of a stream, block or database, for this thread.

- Arguments: the handle, `limit_ms`, the address for a `bool`, or NULL: whether the last one that had it
  [ended without giving it back](process.md#locks).
- Result: an `Error`:
  - `ERROR_TIME_LIMIT`: another thread has it. With a limit of 0, at once.
  - `ERROR_BAD_REQUEST`: this thread has it already; or a handle that isn't open, or is of a listing of keys.
  - `ERROR_GONE`: another thread closed the handle meanwhile.
  - `ERROR_INTERRUPTED`: [a message came](#call-48-process_on_signal) while it waited, and it doesn't have the lock.
  - `ERROR_NO_MEMORY`.
- Errors: a bad address ends the program, before it takes the lock.

## Call 39: res_unlock

Gives it back.

- Arguments: the handle, or any other of the same thing.
- Result: an `Error`: `ERROR_BAD_REQUEST` if this thread doesn't have the lock, or for a wrong handle.
- Errors: none.

## Call 40: res_info

Says what a stream, block or database has open, and the path that it was opened with.

- Arguments: the handle, the address of a `ResourceInfo` (`kernel/resource-info.h`). The program sets two of its
  fields before: `path`, where the path goes, or NULL if it isn't wanted, and `path_size`, how much fits there.
- Result: an [`Error`](drivers.md#errors):
  - `ERROR_BAD_REQUEST`: the path doesn't fit. All the rest is filled in, and `path_size` is what it needs. Also a
    handle that isn't open, and then `path_size` is 0.
  - `ERROR_WRONG_TYPE`: a listing of keys.
  - `ERROR_GONE`: the device went away, or another thread closed the handle.
- Errors: a bad address ends the program. The `ResourceInfo`, and all of `path_size` at `path`, must be memory that it
  may write.

| Field, after the call | |
|---|---|
| `type`, `size`, `changed`, `executable`, `read_only`, `id`, `device` | those of [`stream_info`](stream.md#stream_info). After an error they are zeros, unless only the path didn't fit |
| `path` | the same address. The path is there if it fits, also with `ERROR_GONE` |
| `path_size` | the bytes that the path and its final zero need, also if `path` is NULL |

**The path** is the one given when it was opened:

- A link in it isn't followed, and it doesn't change when the file is renamed. So it is for showing to people. To know
  whether two are the same file, compare `id` and `device`.
- What a program inherits has the path that its parent opened, and what it [took](ipc.md#giving-something-open) the one
  that the giver opened, not the one in `shared`.
- A [block of a stream](#call-41-block_from_stream) has the stream's. The stream of
  [`db_subscribe`](#call-24-db_subscribe) has an empty one.

```c fragment
char path[100];
ResourceInfo info = { .path = path, .path_size = sizeof path };

if (res_info(HANDLE(input), &info) == OK && info.type == RESOURCE_FILE)
    show_progress(path, info.size);
```

## Call 41: block_from_stream

Gives a [block](block.md#block_from_stream) of the file that a stream has open, such as an inherited `input`.

- Arguments: the stream's handle, the address for the block's handle.
- Result: an `Error`: those of [`block_from_stream`](block.md#block_from_stream), `ERROR_BAD_REQUEST` for a handle that
  isn't open or isn't of a stream, or `ERROR_NO_MEMORY`. After an error the block's handle is 0.
- Errors: a bad address ends the program.

## Call 42: memory_more

Gives the program its [next piece of memory](process.md#more-memory), all zeros, which it has until it ends. It is
what a `malloc` is built on.

- Arguments: the address for the piece's address, the address for its size (a `size_t`).
- Result: an [`Error`](drivers.md#errors). After one, both are 0.
  - `ERROR_NO_MEMORY`: there isn't even the smallest piece, `memory_limit` doesn't allow it, or, with memory
    protection, the program has 8 areas already.
- Errors: a bad address ends the program.

## Call 43: thread_start

Starts a [thread](process.md#threads) of this program, which runs `run(data)` and ends when that returns.

- Arguments:
  - the address of its name, for the log and `/proc`: at most 31 bytes of UTF-8. NULL: the program's name.
  - `run`: a function of the program.
  - `data`: any value.
  - the size of its stack in bytes, from 4 KB to 1 MB, rounded up to a power of two. 0: 64 KB.
  - the address for its number, an `int`, or NULL. It is written before the thread begins.
  - the address of [the memory for its stack](process.md#a-stack-of-the-programs-own), or 0 for new memory. With an
    address, the size is exactly that of the memory, from 4 KB to 1 MB, and both are multiples of 16.
- Result: an [`Error`](drivers.md#errors):
  - `ERROR_BAD_REQUEST`: `run` is NULL, or a wrong name, size or alignment.
  - `ERROR_NO_MEMORY`: also beyond the program's [`memory_limit`](process.md#settings), or
    [too many threads](process.md#threads).
- Errors: a bad address ends the program, also if only a part of the stack's memory isn't the program's to write. If `run` isn't in the program's code, the new thread crashes, and the program
  with it: `bad function 0x8`.

## Call 44: thread_number

Says which thread of the program this is.

- Arguments: none.
- Result: its number, 1 for the main thread.
- Errors: none.

## Call 45: process_replace

Turns this program into the one in a file. It keeps its number and its parent: what stays and what goes is in
[process.h](process.md#turning-into-another-program). Any thread may call it.

- Arguments: the address of a `ProcessDescription`, as in [process_start](#call-5-process_start). Its
  `ends_with_parent` is ignored.
- Result: it returns only with an [`Error`](drivers.md#errors), those of `process_start`, and then nothing has changed.
- Errors: a bad address ends the program, as in `process_start`.

## Call 46: file_copy

Copies a file, a link's file, or a folder with all that is in it, between any two places, and returns when it is done. How it
works, and what is refused: [copy.h](copy.md).

- Arguments:
  - the address of the path of the original, and that of the new path: at most 1,023 bytes each. The second is the whole
    new path, never the folder to put it in.
  - `replace`: not 0: a file or link may take the place of a file or link, and a folder that of an empty one.
- Result: an [`Error`](drivers.md#errors), as [`files_copy`](copy.md#files_copy-files_move). After one, what was copied is
  removed, and the original is whole.
  - `ERROR_CANCELLED`: somebody removed its [job](process.md#jobs), `/proc/12/jobs/1`.
  - `ERROR_INTERRUPTED`: "stop" came, and the program has [a function for it](#call-48-process_on_signal). Any other
    message waits until the copy is done.
  - `ERROR_FILE_BAD_NAME`: also a path that is too long.
- Errors: a bad address ends the program.

The thread waits until the end. A program that must go on meanwhile makes the call in a [thread](#call-43-thread_start) of
its own.

## Call 47: file_move

The same, but moves: inside one device only the name changes, and between two it is copied and then the original is
removed.

- Arguments: as in [file_copy](#call-46-file_copy).
- Result: the same. If it fails while it removes the original, the copy is there too, whole, and of a folder maybe only a
  part of the original.
- Errors: a bad address ends the program.

## Call 48: process_on_signal

From now on, each message in the program's [`signals`](process.md#signals) runs this function of the program, wherever the
main thread is: in the middle of a calculation, or in a call that waits, which then
[ends early](#stopping-a-program). How to write one is in
["Being interrupted"](process.md#being-interrupted).

- Arguments: the address of a function that takes and returns nothing. NULL: no more interruptions, and the messages
  only wait to be read.
- Result: an [`Error`](drivers.md#errors):
  - `ERROR_BAD_REQUEST`: it isn't the main thread; or the program hasn't opened its `signals` to read, and then "stop"
    would end it before the function ran.
  - `ERROR_NOT_SUPPORTED`: on the Nano, in a kernel [without memory protection](nano.md#memory-protection).
- Errors: none. The kernel doesn't check the address: with a wrong one, the program crashes when the function should run.

If a message waits in `signals` already, the function runs as soon as this call ends.

## Call 49: res_give

Puts a stream, block or database that the program has open in a [`shared`](ipc.md) folder, where the first program that
opens the path takes it: the same open thing. How it goes on from there is in
["Giving something open"](ipc.md#giving-something-open).

- Arguments: the handle, the address of the path: a new name in a `shared` folder, or in a folder inside one.
- Result: an [`Error`](drivers.md#errors). After one, nothing was given:
  - `ERROR_BAD_REQUEST`: a handle that isn't open.
  - `ERROR_WRONG_TYPE`: a listing of keys.
  - `ERROR_FILE_EXISTS`: the name is taken. Nothing is ever replaced.
  - `ERROR_NOT_SUPPORTED`: the folder isn't a `shared`, or is a pty.
  - `ERROR_FILE_BAD_NAME`, `ERROR_FILE_NOT_FOUND`, `ERROR_FILE_NOT_FOLDER`: of the path. One that is too long is the first.
  - `ERROR_NO_MEMORY`.
  - `ERROR_GONE`: the program or thread of that `shared` has ended.
- Errors: a bad address ends the program.

The handle stays, and is closed as any other.

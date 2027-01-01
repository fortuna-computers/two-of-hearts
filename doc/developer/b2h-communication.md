# b2h-communication.h

Messages and shared memory between programs, and the name that a program is found by
(`library/base2h/communication.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

## What holds for all

The streams of messages and the blocks of shared memory are [res2h](res2h.md)'s: `res2h_create_stream` and
`res2h_create_block` create them, and `res2h_stream_close` and `res2h_block_close` close them. A program creates what
it shares in its own `shared` ([b2h_process_shared](#b2h_process_shared)), where it goes away when the program ends, or
in `/shared`, where it stays.

Errors are the kernel's [`Error`](../user/api.md#errors). Any thread may use these functions.

## Functions

- [b2h_message_send](#b2h_message_send)
- [b2h_message_receive](#b2h_message_receive)
- [b2h_memory_open](#b2h_memory_open)
- [b2h_process_register](#b2h_process_register)
- [b2h_process_shared](#b2h_process_shared)

## b2h_message_send

### Synopsis

```c fragment
Error b2h_message_send(Stream *messages, const void *from, size_t size, uint32_t limit_ms);
```

### Description

Sends one message of `size` bytes to a stream of messages (one created with a `message` size), all of it or nothing.
A message can be empty. `limit_ms` is how long it may wait for room: 0 only tries, `FOREVER` has no limit.

### Return value

`OK`; `ERROR_TIME_LIMIT`: there was no room in time; `ERROR_BAD_REQUEST`: larger than the stream takes;
`ERROR_GONE`: the program that had the stream in its `shared` ended.

## b2h_message_receive

### Synopsis

```c fragment
Error b2h_message_receive(Stream *messages, void *to, size_t size, size_t *got, int *sender, uint32_t limit_ms);
```

### Description

Waits for one message and puts it in `to`, which holds `size` bytes. `got` gets its length, and `sender` the number of
the program that sent it, 0 if no program did. Both can be NULL.

### Return value

`OK`; `ERROR_TIME_LIMIT`; `ERROR_STREAM_MESSAGE_TOO_LONG`: it doesn't fit in `size`, `got` has its length, and it
stays in the stream; `ERROR_GONE`.

## b2h_memory_open

### Synopsis

```c fragment
Error b2h_memory_open(const char *path, unsigned how, Block **shared, void **memory, size_t *size);
```

### Description

Opens a block and maps it in one call. `memory` is all its `size` bytes. All who map the same block, or file, have the
same memory, and see at once what the others write. To take turns, lock it with `res2h_lock`.

`how` is `OPEN_READ`, and then a write to the memory ends the program, or `OPEN_WRITE`, with the others that
`res2h_block_open` takes. A file is read into memory, and saved when the last who mapped it closes it.

`res2h_block_close` takes the memory away.

### Return value

`OK`, or the error of opening or mapping; then nothing stays open, `shared` and `memory` are NULL and `size` is 0.
A block of size 0, which is only a lock, opens too: `memory` points to nothing.

## b2h_process_register

### Synopsis

```c fragment
Error b2h_process_register(const char *name);
```

### Description

Gives this program a name, such as `player/1`, and others find it in `/proc/player/1`, which leads to its folder: its
`shared` is `/proc/player/1/shared`. The rules of a name are in
[Internals](../internals/process.md#registered-names). It is given up when the program ends.

### Return value

`OK`; `ERROR_FILE_EXISTS`: another program has the name; `ERROR_BAD_REQUEST`: NULL; the kernel's error for a name that
isn't allowed.

## b2h_process_shared

### Synopsis

```c fragment
const char *b2h_process_shared(void);
```

### Description

The path of this program's own `shared`, such as `/proc/12/shared`.

### Return value

The text, which stays as long as the program runs.

## Example

A program that takes requests under the name `counter`, and answers each with how many bytes it had. It ends with an
empty one:

```c
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

int main(void)
{
    const StreamOptions messages = { .message = 100 };
    char path[100], request[100];
    Stream *requests;
    size_t size;
    int sender;

    strcat(strcpy(path, b2h_process_shared()), "/requests");
    if (b2h_process_register("counter") != OK || res2h_create_stream(path, &messages) != OK ||
        res2h_stream_open(path, OPEN_READ, &requests, 0) != OK)
        return 1;
    do {
        if (b2h_message_receive(requests, request, sizeof request, &size, &sender, FOREVER) != OK)
            return 1;
        /* answer the program `sender`, in a stream of its own */
    } while (size > 0);
    return 0;
}
```

Another program sends to `/proc/counter/shared/requests`.

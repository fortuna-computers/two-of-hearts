# b2h-thread.h

Threads, which run parts of a program at the same time, and locks, with which they change something together
(`library/base2h/thread.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`: [how a program is linked](README.md#building-it). Any thread may use these functions. How the kernel
runs threads, and what happens when one crashes: [Threads](../internals/process.md#threads).

- [Functions](#functions)
- [What to take care of](#what-to-take-care-of)
- [Example](#example)

## Functions

- [b2h_thread_start](#b2h_thread_start)
- [b2h_thread_wait](#b2h_thread_wait)
- [b2h_lock_create](#b2h_lock_create)

Taking a lock, giving it back and closing it are functions of [res2h.h](res2h.md).

## What to take care of

- **What `data` points to must exist for as long as the thread uses it.** A variable of the function that calls
  `b2h_thread_start` is gone when that function returns, unless it waits for the thread first.
- **When `main` returns, the program ends**, with all its threads. Wait for those that must finish.
- **How many fit**: on the PC, 63 beside the main one. On the Nano 7 in a small program, and fewer in one that uses
  much memory: the [pieces of memory](../internals/process.md#more-memory) that `malloc` asks for come out of the same 8 areas.
- **With a [function for the signals](b2h-signal.md#b2h_signal_on)**, a wait of the main thread ends early when that
  function has run: call again. Inside the function, `b2h_thread_wait` only looks, and the other two must not be called.
- A program that has waited for a child, or reads its signals, doesn't see "stop" while it waits for a thread, but only
  [when it next waits for a child or reads them](b2h-process.md#waiting-for-the-children).
- Each thread has a stack of 64 KB and its own `errno`.
- **A lock takes time**: on the Nano about 79 us to take it and give it back. Take it once for a whole step, not for each
  number that is added.

## b2h_thread_start

### Synopsis

```c fragment
Error b2h_thread_start(void (*run)(void *), void *data,
                       int *number);
```

### Description

Runs `run(data)` in a new thread, beside the one that calls. The thread ends when `run` returns.

If there is no memory and another thread ended a short time ago, it tries again for up to 100 ms, since the stack of that one
may be about to come back.

### Parameters

- `run`: the function.
- `data`: any value, given to it.
- `number`: receives the thread's number. It is there before `run` begins, so `data` may lead to it. It can be NULL.

### Return value

- `OK`
- `ERROR_NO_MEMORY`: also when the program has too many threads.
- `ERROR_BAD_REQUEST`: `run` is NULL.

## b2h_thread_wait

### Synopsis

```c fragment
Error b2h_thread_wait(int number, uint32_t limit_ms);
```

### Description

Waits until a thread has ended. Each end is given once, whether it comes before or during the wait. So a thread that nobody
waits for leaves a few bytes in this program until it ends.

### Parameters

- `number`: the one from `b2h_thread_start`.
- `limit_ms`: 0 only looks. `FOREVER` has no limit.

### Return value

- `OK`
- `ERROR_TIME_LIMIT`: it hasn't ended.
- `ERROR_NOT_FOUND`: its end was already given, or `b2h_thread_start` didn't start it, as the main thread. If several
  threads wait for the same one, one gets `OK` and the others this.
- `ERROR_BAD_REQUEST`: a thread can't wait for itself.
- `ERROR_INTERRUPTED`: in the main thread, the [function for the signals](b2h-signal.md#b2h_signal_on) ran. Never with a
  limit of 0.
- `ERROR_NO_MEMORY`

## b2h_lock_create

### Synopsis

```c fragment
Error b2h_lock_create(Block **lock);
```

### Description

Creates a lock for the threads of this program. It has no path, so no other program can use it.

- `res2h_lock(HANDLE(lock), limit_ms, &died)` takes it, and `res2h_unlock(HANDLE(lock))` gives it back. Only the thread that
  took it can do that. If a thread ends with it, the next one is told by `died`: [Locks](../internals/process.md#locks).
- `res2h_block_close(lock)` closes it.
- A lock for several programs has a path: create it with `res2h_create_block` and the size 0, and each opens it with
  `res2h_block_open`.

### Return value

`OK`, or `ERROR_NO_MEMORY`.

## Example

Two threads add to the same sum, and take the lock once each:

```c
#include "base2h/base2h.h"
#include "res2h/res2h.h"

static Block *lock;
static int sum;

static void add(void *data)
{
    const int *until = data;
    int own = 0;

    for (int i = 1; i <= *until; i++)
        own += i;
    if (res2h_lock(HANDLE(lock), FOREVER, NULL) != OK)
        return;
    sum += own;
    res2h_unlock(HANDLE(lock));
}

int main(void)
{
    int until[2] = { 10, 20 }, numbers[2];

    if (b2h_lock_create(&lock) != OK)
        return 1;
    for (int i = 0; i < 2; i++)
        if (b2h_thread_start(add, &until[i], &numbers[i]) != OK)
            return 1;
    for (int i = 0; i < 2; i++)
        b2h_thread_wait(numbers[i], FOREVER);
    return sum == 265 ? 0 : 1;
}
```

`test/programs/try-threads.c` is a larger one.

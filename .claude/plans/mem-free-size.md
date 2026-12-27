# `mem_free_size()` (7.20)

Goal: `ramdisk` learns how much memory is free without going through the whole heap of the Nano.

Decisions: `modules/kernel/ramdisk.md` "`platform.h` gets `mem_free_size()`".

## What the code needs

`kernel/platform.h`, beside `mem_info`:

```c
/* The same as MemInfo's free, but quick: mem_info goes through the whole heap on the Nano. */
size_t mem_free_size(void);
```

- `platform/nano/memory.c`: `heap_caps_get_free_size(MALLOC_CAP_SPIRAM)`. In IDF 6.1 it only adds up a counter of each heap, without a lock (`heap_caps.c:294`, `multi_heap.c:380`), so after a crash it needs no check of `heap_locked_by_stopped_core`, and gives the number even when `mem_info` gives zeros.
- `platform/pc/memory.c`: `mem_info`'s calculation of `free` moves here, and `mem_info` calls it.
- `kernel/ramdisk.c:70`, `available`: use it. Its comment about going through the whole heap goes; one question for each call stays, since `count_that_fits` needs a single answer.
- `kshell` keeps `mem_info`: it also shows the largest piece.

## Tests

- `test/platform/inside.c`, `test_memory`: `mem_free_size()` equals `free` of `mem_info` before, during and after the block.
- `test/nano/crash.c`, `look_after_freeze`: `mem_free_size()` is more than 0 and less than 32 MB, whichever core crashed. `test/pc/crash.c`: the same as `memory.free`.
- `test/kernel/ramdisk.c`: `free_memory` uses it, and so `measure` measures it; the log line names it in place of `mem_info`.

## Steps

1. The function on both platforms, with its tests; then `ramdisk`.
2. `make test`; on the Nano, only over the cable: `make nano-test TESTS="inside crash ramdisk"`. Take `TEST.lock` as the `/dev` skill says.
3. Put the new times in `doc/internals/ramdisk.md`. Before: 1 MB written in 24.4 ms, 10.5 of them in `mem_info`. If the Nano isn't connected, commit without this and leave the measurement as an open row in `TASKS.md`.

## Documents

- `doc/internals/platform.md`: a section `mem_free_size` after `mem_info`, and the line in the list at the top.
- `doc/internals/ramdisk.md`: the paragraph and the table on the speed, and what follows about larger files, if the measurement confirms that it is over.
- `modules/kernel/ramdisk.md`: take "not built yet" from the decision and add the new time.

## Open

Nothing.

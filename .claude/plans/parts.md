# 4.1a Parts, with the counts of errors and restarts

**Goal:** every driver and kernel module is a `Part`, in one list, with a status and counts of its errors and restarts. No commands and no values yet (4.1b, 4.1c, 4.2).

**Decisions:** DECISIONS "Parts: one table for kshell and for programs (4.1)", "Drivers and modules count their errors", "Names of drivers and modules". Nothing here may mention or depend on kshell.

## Interface

`kernel/error.h`, `kernel/error.c`: `Error` and `error_text`, moved unchanged out of `driver.h` and `driver.c`. `driver.h` includes it, so nothing else changes its includes.

`kernel/part.h`:

```c
typedef enum { PART_STOPPED, PART_STARTING, PART_WORKING, PART_RESTARTING, PART_FAILED } PartPhase;

typedef struct {
    PartPhase phase;
    Error error;  /* why it failed */
    Part *cause;  /* the driver below that failed first, or NULL */
} PartStatus;

typedef struct {
    unsigned errors, restarts; /* since the computer started */
    Error last_error;          /* OK if there was none */
    uint64_t last_error_us;
} PartCounts;

struct Part {
    const char *name;
    /* For the common part only: */
    PartStatus status;
    PartCounts counts;
    bool is_driver;
    Part *next;
};

void part_register(Part *part);                       /* modules: before drivers_start */
void part_set_failed(Part *part, Error e);            /* modules; OK: it works again */
void part_count_error(Part *part, Error e);           /* a fault of the part itself; from threads */
Part *part_next(Part *previous);                      /* NULL gives the first */
Part *part_find(const char *name);                    /* NULL if there is none */
void part_status(Part *part, PartStatus *status);
void part_counts(Part *part, PartCounts *counts);
```

- `PartStatus` replaces `DriverStatus`, `DriverPhase` and `driver_status`: same meaning and values, with `PART_` for `DRIVER_`.
- `Driver` gets `Part part` as its **first** member, in place of `name` and of `state.status`. A driver's initializer becomes `.common = { .part = { .name = "sd" }, .type = ... }`.
- One lock for everything: `drivers_lock` moves to `part.c` as `parts_lock` (`part_internal.h`), and covers the list, statuses and counts besides what it covered before. `part_internal.h` also has `parts_init` (called by `drivers_init`), `part_count_error_locked`, and what `drivers_start` needs to add its drivers and close the list.
- After `drivers_start` the list never changes, so it can be read without the lock, also after a crash.

Kernel crashes, each naming the part: no name or an empty one; a name already in the list; `part_register` after `drivers_start`. `part_set_failed` on a driver.

## What is counted

| Event | Where in `driver.c` | Error counted for |
|---|---|---|
| A request got `ERROR_NO_ANSWER` | `retry()`, only when it isn't a fault another thread already met (`starts != seen`) | the driver of the request |
| `ERROR_DISK_DAMAGED` given to `driver_retry` | `driver_retry()`, before it returns false | the same |
| The driver stopped by itself | `handle_asked()`, as `ERROR_NO_ANSWER` | the driver that asked |
| `start` returned an error | `start_driver()` | that driver, not those above it |

Not counted: all other errors given to `driver_retry`, `give_up()` (its cause was counted already), a driver that wasn't started because the one below failed.

`restarts` goes up in `start_driver()` whenever `start` is called and had been called before: so for every driver of the group, also by hand. A restart never clears the counts.

## Steps
1. `error.h`, `error.c`.
2. `part.h`, `part.c`, `part_internal.h`; `driver.c`, `device.c` and `driver_internal.h` use them.
3. The initializers of all drivers in `platform/pc` and of the fakes in `test/`. `test/pc/screen.c` uses `DriverStatus`. The builds find new files in `kernel/` by themselves (`kernel.cmake`, `Makefile`).
4. `grep` the open plans in `.claude/plans/` for `.name =`, `DriverStatus` and `driver_status`, and correct them (`nano-serial.md` above all).
5. Create `.claude/modules/kernel/parts.md` with a Code map, add it to the index at the end of `design.md`, and correct the Code map of `drivers.md`.

## Tests
- `test/kernel/parts.c`, on the board too (`test/nano/tests.txt`, `fresh`, among the drivers): a module working, failed and working again; its counts; `part_next` gives every part once, modules and drivers; `part_find`, also for a name that doesn't exist.
- `test/kernel/drivers.c`: the counts after each existing case. In particular: two threads meeting the same fault count 1 error and 1 restart; a codec that recovers only when the bus restarts (codec: 1 error, 2 restarts; bus and rtc: 0 errors, 1 restart); a start that fails; one stopped because the driver below failed; `ERROR_DISK_DAMAGED` counts without a restart; `ERROR_BAD_REQUEST` and a network error count nothing; a restart by hand keeps the counts.
- `test/pc/misuse.c` and `crashes.sh`: two parts with one name, a module with a driver's name, registering too late.
- `make test`, `make test-threads`, `make test-memory`.

## Documentation
New page `doc/internals/parts.md` (linked in the index): what a part is, the header, what counts as an error. `drivers.md`: the struct, `driver_status` gone, a line on counts in "Restarts" and "Writing a driver".

## Open
Nothing.

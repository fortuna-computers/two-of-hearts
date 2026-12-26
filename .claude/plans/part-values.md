# 4.1b The values of a part

**Goal:** a part describes its values in a table; common functions read, print, parse, change and check them. After 4.1a.

**Decisions:** DECISIONS "Parts: one table for kshell and for programs (4.1)", "Each driver and module has a table of its values", "Kshell points at what looks wrong: `check`". Nothing here may mention or depend on kshell: a program will use the same functions through `introspection` (7.18), while other programs run.

## Interface

`kernel/value.h`, included by `part.h`:

```c
typedef enum {
    VALUE_END, /* a row of zeros ends a table */
    VALUE_BOOL,
    VALUE_INT, VALUE_UNSIGNED,          /* int, unsigned */
    VALUE_UNSIGNED16,
    VALUE_INT64, VALUE_UNSIGNED64,
    VALUE_TEXT,         /* a char array, in place */
    VALUE_TEXT_POINTER, /* a const char *, which may be NULL */
    VALUE_ERROR,
    VALUE_TIME,         /* uint64_t, microseconds since the start; 0: never */
    VALUE_NAMED,        /* an enum; its texts are in names */
    VALUE_LIST,
} ValueType;

struct Value {
    const char *name;
    ValueType type;
    void *where;          /* or NULL, and then: */
    size_t offset;        /* from the beginning of the item, or of the Part */
    const char *help;     /* one line, or NULL */
    const char *const *names; /* VALUE_NAMED: ends with NULL */
    bool writable;        /* a plain write to memory does no harm */
    Error (*change)(const ValueData *); /* or this makes the change */
    int64_t min, max;               /* what can be set; both 0: anything */
    int64_t normal_min, normal_max; /* outside them it looks wrong; 0: no limit on that side */
    /* VALUE_LIST: where is the pointer to the first item */
    size_t next;          /* offset of the pointer to the next item */
    const Value *item;    /* the rows of each item, with offset */
};
```

- `ValueData`: the type and a union (bool, int64, uint64, Error, text of 64 bytes). A longer text is cut and marked with "...".
- `Part` gets `Lock *lock` (NULL: none needed) and `const Value *values` (NULL: none).
- A row is `{ "volume", VALUE_UNSIGNED, &volume, .change = change_volume }`: keep the first three fields in this order. No existing `Error` text or type name may be reused for another meaning.

Functions (exact names are the developer's, the split isn't):
- Go through a part's rows, own first, then the free ones; find one by name. Each gives a small struct with the part, the row, the base address and the lock that covers it.
- Read a row into a `ValueData`, under its lock. Read item number *n* of a list: all its rows at once, under the lock, so that an item is never half old and half new; it says when there is no such item. Reading stops at 1,000 items, and the caller can tell that it did.
- `ValueData` to text and back, using the row. Text to value refuses, with `ERROR_BAD_REQUEST`: something left over, overflow, a sign on an unsigned, an unknown name. `VALUE_TIME` prints as "3 min ago" or "never"; bool as "yes"/"no" (and accepts them, plus "true"/"false").
- Change a row. `ERROR_NOT_SUPPORTED`: read-only. `ERROR_BAD_REQUEST`: outside `min`/`max`. `writable` writes under the lock; `change` is called **without** it. For a driver's own rows, `driver_begin` and `driver_end` go around both, so that the driver can't stop in the middle; not working gives `ERROR_GONE`.
- Is a value normal; and all that looks wrong in a part, as lines of text in a buffer: failed and why, errors in the last 10 minutes, values that aren't normal (with the limit). Rows of list items aren't checked.
- `parts_crashed()`: from then on no function takes a lock, and only `writable` rows can be changed. 4.2 calls it.

Free rows, for every part: `state`, `error`, `errors`, `restarts`, `last_error`, `last_error_time`; for drivers also `uses` if simple to do, and the list `devices` (name). They are covered by `parts_lock`. A part's own row with the name of a free one is a kernel crash at registration, as are two equal names, a row with `writable` and `change`, and a `VALUE_NAMED` without names. Drivers' tables are checked when `drivers_start` adds them.

## Steps
1. `value.h`, `value.c`: types, text, limits; no parts.
2. `part.h`, `part.c`: rows, locks, lists, changes, what looks wrong. If `part.c` gets large, the values go in `part-values.c`.
3. The free rows.
4. Code map of `modules/kernel/parts.md`.

## Tests
- `test/kernel/values.c`: every type to text and back, at its smallest and largest number; each refusal; cut text; time at 0, seconds, minutes, hours, days.
- `test/kernel/part-values.c`, both also on the board: a fake module and a fake driver. Read-only, `writable`, `change` that fails; limits, inclusive; a change on a stopped driver is `ERROR_GONE`; `change` may take the part's lock; empty list, one item, 1,000, 1,001, and one that points to itself; an item removed between two reads; two threads, one changing a pair of fields of an item under the lock and one reading, never see half; what looks wrong: nothing, each case, and an error 10 minutes old (set `last_error_us` in the test).
- After `parts_crashed()`: reading works while another thread holds the lock, and `change` is refused. In a test of its own, since there is no way back.
- `misuse.c`: each crash of the last paragraph above.
- `make test`, `make test-threads`, `make test-memory`.

## Documentation
`doc/internals/parts.md`: writing a table, each type, limits, locks, lists, the functions. Also the rule that no table shows a secret, such as a Wi-Fi password or a Bluetooth key. `drivers.md` "Writing a driver": a pointer to it.

## Open
- Checking that an address is readable before following it, after a crash, needs a new platform call: 4.2.
- A `normal_max` of 0 can't be said ("no lost bytes at all"). Add it when a value needs it.

# Parts

A **part** is a driver or a kernel module. All of them are in one list, each with its name,
its status, the counts of its errors and restarts, a table of its values and one of its
actions, so that one piece of code can look at any of them and command it.

- [What counts as an error](#what-counts-as-an-error)
- [Values](#values)
- [Actions](#actions)
- [part.h](#parth)
- [value.h](#valueh)

A [driver](drivers.md) is in the list when the drivers start; it does nothing for that. A
module registers itself before:

```c fragment
static Part part = { .name = "audio" };

part_register(&part);
```

The kernel crashes, with the name in the message, if two parts have the same one, or if a
part comes after `drivers_start`. A part without a name is a kernel crash too.

## What counts as an error

Only a fault of the part itself, not the mistake of a caller or a wrong Wi-Fi password. For
drivers, the common part counts:

| Event | Error counted | For |
|---|---|---|
| A request got no answer | `ERROR_NO_ANSWER` | the driver of the request |
| The hardware stopped by itself | `ERROR_NO_ANSWER` | the driver that asked for a restart |
| `start` failed | what it returned | that driver |
| The disk is damaged there | `ERROR_DISK_DAMAGED` | the disk's driver |

- A fault counts once, even if two threads met it or it took several restarts to recover.
- A driver that wasn't started because the one below failed has no error of its own.
- `restarts` goes up in every driver that is started again: the one at fault, those that
  use it, and also by hand.
- Nothing clears the counts until the computer restarts.

A driver that fails and recovers again and again is working each time one looks; its
counts tell. The [log](kernel-log.md) has the details of each error.

A module counts its own with [`part_count_error`](#part_count_error).

## Values

A part can show what it has in memory, such as its volume or its open connections, in a
table with one row for each value. Common code then reads, prints, checks and changes them,
without knowing the part:

```c fragment
static const Value values[] = {
    { "volume", VALUE_UNSIGNED, &volume, .max = 100,
      .change = change_volume },
    { "gaps", VALUE_UNSIGNED, &gaps, .normal_max = 100,
      .help = "times that the sound ran out" },
    { "connections", VALUE_LIST, &connections,
      .next = offsetof(Connection, next), .item = connection_values },
    { 0 },
};

static Part part = {
    .name = "audio", .lock = &audio_lock, .values = values
};
```

A row with only the first three fields must name the third (`.where = &gaps`), or the
compiler warns that the others are missing.

**No table shows a secret**, such as a Wi-Fi password or a Bluetooth key: programs can read all
of them, through [introspection](introspection.md). There, the name of a part, value, action or
argument has at most 31 characters, and a help text 127; `test/pc/introspection.c` fails if one of
the emulator's is longer.

Every part has these rows without writing them: `state`, `error`, `errors`, `restarts`,
`last_error` and `last_error_time`. A driver also has the list `devices`.

A mistake in a table is a kernel crash when the part enters the list (for a driver, in
`drivers_start`), with the names in the message: two equal names, also with a row that every
part has; `writable` and `change` together; a `VALUE_NAMED` without names; and others.

### Types

| Type | In memory | As text |
|---|---|---|
| `VALUE_BOOL` | `bool` | `yes`, `no` |
| `VALUE_INT`, `VALUE_UNSIGNED` | `int`, `unsigned` | `40` |
| `VALUE_UNSIGNED16` | `uint16_t` | `40` |
| `VALUE_INT64`, `VALUE_UNSIGNED64` | `int64_t`, `uint64_t` | `40` |
| `VALUE_TEXT` | an array of `char` | the text |
| `VALUE_TEXT_POINTER` | `const char *` | the text; empty if NULL |
| `VALUE_ERROR` | `Error` | `not answering` |
| `VALUE_TIME` | `uint64_t`, as `time_now_us`; 0: never | `3 min ago`, `never` |
| `VALUE_NAMED` | an `enum` from 0 | its text in `names` |
| `VALUE_LIST` | a pointer to the first item | |

A text longer than 63 characters is cut when read, and ends with `...`.

### Limits

- `min` and `max` are what can be set, both included. Both 0: anything.
- `normal_min` and `normal_max` say when a value looks wrong. 0 means no limit on that
  side, so "none at all" can't be said.

Only numbers have limits.

### Locks

`lock` in the `Part` covers all the values of its table, and is NULL if they need none.
It must be ready before the part is in the list: for a driver, before `drivers_start`, not
in its `start`. The common code holds it only to copy a value, or one item of a list.

### Changing

A value is read-only, unless its row has one of these:

- `.writable = true`: a plain write to memory does no harm. It is done with the lock held,
  and also works after a kernel crash. Not for texts, times and lists.
- `.change`, a function that makes the change and returns an error or `OK`. It is called
  **without** the lock, since it calls the part's normal functions, and programs may be
  running. The value it gets is already inside `min` and `max`.

For a driver, [`driver_begin`](drivers.md#driver_begin) and `driver_end` go around both, so
it can't stop in the middle. For the same reason, `change` never calls `driver_retry` or
`driver_restart`, which would wait for it to end.

### Lists

A linked list in memory. `where` is the address of the pointer to the first item, `next` the
offset of the pointer to the next one (below 64 KB), and `item` the rows of each item, which use
`offset`. A row has `names` or `item`, never both: they share their place.

```c fragment
static const Value connection_values[] = {
    { "number", VALUE_INT, .offset = offsetof(Connection, number) },
    { "failed", VALUE_BOOL, .offset = offsetof(Connection, failed) },
    { 0 },
};
```

Lists are read-only, and an item has no list inside. Only the first 1,000 items are read, so
a list damaged by a crash can't trap the reader.

## Actions

A part can be told to do something by its name, such as to restart. The table has one row
for each action, and common code finds them, checks their arguments and runs them:

```c fragment
static const Value tone_arguments[] = {
    { "frequency", .type = VALUE_UNSIGNED, .min = 20, .max = 20000 },
    { "milliseconds", .type = VALUE_UNSIGNED, .max = 5000 },
    { 0 },
};

static const Action actions[] = {
    { "tone", tone_arguments, "plays a test tone", .run = play_tone },
    { 0 },
};

static Part part = { .name = "audio", .actions = actions };
```

- `arguments` has a row for each argument, with the same [types](#types) and limits as a
  value, or is NULL. Times and lists can't be arguments. All are needed, at most 8
  (`ACTION_ARGUMENTS_MAX`).
- `help` is one line, or NULL.
- `after_crash`: it also runs after a kernel crash, so it takes no lock and trusts nothing.

```c fragment
Error (*run)(Part *, const ValueData *arguments, char *answer, size_t size);
```

- It gets one `ValueData` for each argument, already checked.
- `answer` is empty, and may get one line of text of up to `size` bytes, also with an error.
  `size` may be 0.
- It is called without the part's lock, maybe by several threads at once and while programs
  run, and ends within a known time.
- For a driver, [`driver_begin`](drivers.md#driver_begin) and `driver_end` go around it, so
  it can't stop in the middle. For the same reason, it never calls `driver_retry` or
  `driver_restart`.

Every driver has the action `restart` without writing it: it calls
[`driver_restart`](drivers.md#driver_restart), also on a driver that has failed.

A mistake in the table is a kernel crash when the part enters the list: two equal names, or
one that every driver has; no `run`; an argument without a name, of a type that can't be
made from text, or with another mistake that a value can't have.

## part.h

`kernel/part.h`.

For modules: [`Part`](#part), [`part_register`](#part_register),
[`part_set_failed`](#part_set_failed), [`part_count_error`](#part_count_error).

For who looks at the parts: [`part_next`](#part_next), [`part_find`](#part_find),
[`part_status`](#part_status), [`part_counts`](#part_counts),
[`part_problems`](#part_problems), [`parts_crashed`](#parts_crashed). For the values:
[`part_value_at`](#part_value_at), [`part_value_find`](#part_value_find),
[`part_value_read`](#part_value_read), [`part_value_item`](#part_value_item),
[`part_value_change`](#part_value_change). For the actions:
[`part_action_at`](#part_action_at), [`part_action_find`](#part_action_find),
[`part_action_run`](#part_action_run).

### Part

```c fragment
struct Part {
    const char *name;
    Lock *lock;
    const Value *values;
    const Action *actions;
    PartStatus status;
    PartCounts counts;
    bool is_driver;
    Part *next;
};
```

The part fills in `name` and, if it has [values](#values), `lock` and `values`, and if it has
[actions](#actions), `actions`; the rest starts as zeros and belongs to the common part. The struct must stay. That of a driver is the first member of its
[`Driver`](drivers.md#driver).

### part_register

```c fragment
void part_register(Part *part);
```

Adds a module to the list, as working. After `drivers_init` and before `drivers_start`.

### part_set_failed

```c fragment
void part_set_failed(Part *part, Error e);
```

The module has failed because of `e`; with `OK`, it works again. It counts nothing. For a
driver it is a kernel crash, since the common part sets a driver's status.

### part_count_error

```c fragment
void part_count_error(Part *part, Error e);
```

Counts a fault of the part. It doesn't change the status. From threads only.

### part_next

```c fragment
Part *part_next(Part *previous);
```

Goes through the list: NULL gives the first part, and the last gives NULL. Modules come
first, in the order they registered, then the drivers in the order they start.

```c fragment
for (Part *p = part_next(NULL); p; p = part_next(p))
    show(p);
```

After `drivers_start` the list never changes. So this function and `part_find` take no
lock, and also work after a kernel crash.

### part_find

```c fragment
Part *part_find(const char *name);
```

The part with this name, or NULL.

### part_status

```c fragment
void part_status(Part *part, PartStatus *status);
```

Fills in:

- `phase`: `PART_STOPPED`, `PART_STARTING`, `PART_WORKING`, `PART_RESTARTING` or
  `PART_FAILED`. A driver with nothing connected is working. A module is only working or
  failed.
- `error`: why it failed.
- `cause`: the driver below that failed first, or NULL if it was this part.

### part_counts

```c fragment
void part_counts(Part *part, PartCounts *counts);
```

Fills in `errors` and `restarts`, `last_error` (`OK` if there was none), and
`last_error_us`, its time as [`time_now_us`](platform.md#time_now_us) gives it.

### part_problems

```c fragment
size_t part_problems(Part *part, char *text, size_t size);
```

Writes what looks wrong in the part, one line for each thing:

```
sound: failed: not answering
sound: error 2 min ago: not answering (3 since the computer started)
sound: gaps is 140, normally at most 100
```

- An error is there for 10 minutes. Only the last one is known.
- The values inside lists aren't checked.

Returns the length of all the lines, as `snprintf`: 0 if all is well, and `size` or more if
the text was cut.

### parts_crashed

```c fragment
void parts_crashed(void);
bool part_after_crash(void); /* it was called */
```

For after a kernel crash, or when [kshell ends the OS](kernel-kshell.md#ending-the-os): a lock may
never be released. From then on, the functions for
who looks at the parts take no lock, `part_value_change` only changes values that are
`writable`, and `part_action_run` only runs actions with `after_crash`. There is no way back.
Addresses in lists and texts are checked before they are used: a text that can't be read is
`(damaged)`.

### part_value_at

```c fragment
typedef struct {
    Part *part;
    const Value *row;
    void *where;    /* its address */
    Lock *lock;     /* what covers it, or NULL */
} PartValue;

bool part_value_at(Part *part, unsigned number, PartValue *value);
```

Goes through the values of a part: number 0 is the first of its own table, and after those
come the ones that every part has. False if there are no more.

```c fragment
for (unsigned i = 0; part_value_at(part, i, &value); i++)
    show(&value);
```

### part_value_find

```c fragment
bool part_value_find(Part *part, const char *name, PartValue *value);
```

The value with this name. False if there is none.

### part_value_read

```c fragment
Error part_value_read(const PartValue *value, ValueData *data);
```

Copies the value, with its lock held. `ERROR_BAD_REQUEST` if it is a list.

### part_value_item

```c fragment
ItemStatus part_value_item(const PartValue *list, unsigned number,
                           ValueData *data, size_t count);
```

Reads one item of a list, from number 0. `data` gets the first `count` values of the item,
in the order of its rows, all copied at once: an item is never half old and half new.

- `ITEM_OK`.
- `ITEM_NONE`: the list ended before it.
- `ITEM_TOO_MANY`: the list goes on after its first 1,000 items (`PART_LIST_MAX`), which
  aren't read.
- `ITEM_DAMAGED`: only after [`parts_crashed`](#parts_crashed): the list goes to an address where
  no item can be.

The list may change between two calls, so an item may be missed or appear twice.

### part_value_change

```c fragment
Error part_value_change(const PartValue *value, const ValueData *data);
```

[Changes](#changing) a value.

- `ERROR_NOT_SUPPORTED`: it is read-only.
- `ERROR_BAD_REQUEST`: `data` has another type, or is outside `min` and `max`.
- `ERROR_GONE`: the driver isn't working.
- Any other: what `change` returned.

```c fragment
e = value_from_text(value.row, "40", &data);
if (e == OK)
    e = part_value_change(&value, &data);
```

### part_action_at

```c fragment
const Action *part_action_at(Part *part, unsigned number);
```

Goes through the actions of a part: number 0 is the first of its own table, and after those
comes `restart`, for a driver. NULL if there are no more.

### part_action_find

```c fragment
const Action *part_action_find(Part *part, const char *name);
```

The action with this name, or NULL.

### part_action_run

```c fragment
Error part_action_run(Part *part, const Action *action,
                      const char *const arguments[], unsigned count,
                      char *answer, size_t size);
```

Runs one of the part's actions, with `count` arguments as text, and waits until it ends.
Never from `added_event` or `removed_event`. `answer` gets a line of text, or an empty one.
It may be NULL if `size` is 0.

- `ERROR_BAD_REQUEST`: a wrong argument, or a wrong number of them. The action didn't run,
  and `answer` says why: `percent must be a number from 0 to 100`.
- `ERROR_NOT_SUPPORTED`: the kernel has crashed, and the action isn't for that.
- `ERROR_GONE`: the driver isn't working. Not for `restart`.
- Any other: what the action returned.

```c fragment
const char *const arguments[] = { "440", "500" };

action = part_action_find(part, "tone");
if (action)
    e = part_action_run(part, action, arguments, 2, answer, sizeof answer);
```

## value.h

`kernel/value.h`: one value and its row, without parts. `Value` is the row, explained in
[Values](#values). `ValueData` is a copy of a value: its `type`, and one of `boolean`,
`number`, `unsigned_number`, `error` and `text`.

### value_to_text

```c fragment
void value_to_text(const Value *row, const ValueData *data,
                   char *text, size_t size);
```

Writes the value as in the table of [types](#types). `VALUE_TEXT_SIZE` bytes are enough. A
`VALUE_NAMED` with no text for its number gives `unknown (7)`.

### value_from_text

```c fragment
Error value_from_text(const Value *row, const char *text, ValueData *data);
```

The opposite. `VALUE_BOOL` also takes `true` and `false`.

- `ERROR_BAD_REQUEST`: not a value of this type: something left over, a number too large for
  the type, a sign on an unsigned, an unknown name, a text of more than 63 characters.
- `ERROR_NOT_SUPPORTED`: a time or a list.

It doesn't look at `min` and `max`: `value_allowed` does.

### value_allowed and value_normal

```c fragment
bool value_allowed(const Value *row, const ValueData *data);
bool value_normal(const Value *row, const ValueData *data);
```

Whether the value can be set, and whether it looks right ([Limits](#limits)).

### value_wanted and value_normal_limits

```c fragment
void value_wanted(const Value *row, char *text, size_t size);
void value_normal_limits(const Value *row, char *text, size_t size);
```

The same limits in words, for messages: `a number from 0 to 100`, `yes or no` or
`one of: slow fast`; and `normally at most 100`, or an empty text if the row has no such
limit. Cut if longer than `size`.

### value_read and value_write

```c fragment
void value_read(const Value *row, const void *where, ValueData *data);
void value_write(const Value *row, void *where, const ValueData *data);
```

Between memory and a copy, without any lock or check. For a part's values, use
`part_value_read` and `part_value_change`.

# Parts

A **part** is a driver or a kernel module. All of them are in one list, each with its name,
its status, and the counts of its errors and restarts, so that one piece of code can look at
any of them.

- [What counts as an error](#what-counts-as-an-error)
- [part.h](#parth)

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

## part.h

`kernel/part.h`.

For modules: [`Part`](#part), [`part_register`](#part_register),
[`part_set_failed`](#part_set_failed), [`part_count_error`](#part_count_error).

For who looks at the parts: [`part_next`](#part_next), [`part_find`](#part_find),
[`part_status`](#part_status), [`part_counts`](#part_counts).

### Part

```c fragment
struct Part {
    const char *name;
    PartStatus status;
    PartCounts counts;
    bool is_driver;
    Part *next;
};
```

The part fills in only `name`; the rest starts as zeros and belongs to the common part. The
struct must stay. That of a driver is the first member of its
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
first, in the order they registered, then the drivers as in the platform's list.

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

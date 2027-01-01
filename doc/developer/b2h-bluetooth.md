# b2h-bluetooth.h

Bluetooth keyboards and mice: searching for them, pairing, listing and forgetting the paired ones, and the radio
(`library/base2h/bluetooth.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`. What is below it, and can also be used by path:
[Bluetooth](../internals/bluetooth.md).

- [What holds for all](#what-holds-for-all)
- [Functions](#functions)
- [Example](#example)

## What holds for all

**Only keyboards and mice.** On the Nano a paired mouse connects, but nothing reads its movement yet.

**Addresses** are texts such as `"C4:12:F5:0A:33:01"`, in capitals or small letters. Anything else is
`ERROR_BAD_REQUEST`.

**Without a radio** all functions give `ERROR_FILE_NOT_FOUND`.

**Limits.** `limit_ms` is how long a function may wait: 0 only tries, `FOREVER` has no limit.

```c fragment
typedef enum { B2H_KEYBOARD, B2H_MOUSE, B2H_OTHER_DEVICE } B2hBluetoothKind;

typedef struct {
    char address[18];
    char name[49];         /* "": not known */
    B2hBluetoothKind kind;
    int signal;            /* dBm; 0: not known, or a paired one */
    bool close;            /* may pair without a number */
    bool connected;        /* only of a paired one */
} B2hBluetoothDevice;
```

## Functions

- [b2h_bluetooth_search_open](#b2h_bluetooth_search_open), [b2h_bluetooth_search_list](#b2h_bluetooth_search_list),
  [b2h_bluetooth_search_close](#b2h_bluetooth_search_close),
  [b2h_bluetooth_search_handle](#b2h_bluetooth_search_handle)
- [b2h_bluetooth_pair](#b2h_bluetooth_pair), [b2h_bluetooth_pair_next](#b2h_bluetooth_pair_next),
  [b2h_bluetooth_pair_close](#b2h_bluetooth_pair_close), [b2h_bluetooth_pair_handle](#b2h_bluetooth_pair_handle)
- [b2h_bluetooth_paired](#b2h_bluetooth_paired), [b2h_bluetooth_forget](#b2h_bluetooth_forget),
  [b2h_bluetooth_radio](#b2h_bluetooth_radio)

## b2h_bluetooth_search_open

### Synopsis

```c fragment
Error b2h_bluetooth_search_open(B2hBluetoothSearch **search);
```

### Description

Begins a search, which goes on until `b2h_bluetooth_search_close`, or the end of the program. Keep it open until the
pairing is over. One thread at a time uses it.

### Return value

`OK`, and `*search`. After an error it is NULL.

## b2h_bluetooth_search_list

### Synopsis

```c fragment
Error b2h_bluetooth_search_list(B2hBluetoothSearch *search,
                                B2hBluetoothDevice *list, int most,
                                int *count, uint32_t limit_ms);
```

### Description

Puts in `list` what is near, at most `most`, in the order in which it was found, and in `*count` how many. The first
call gives at once what there is, which may be nothing. Each later call waits until something has changed, a signal
too, and gives the whole list again.

One that is silent for 10 s leaves the list, and so does one that is connected, which a search doesn't find. With the
radio off the list is empty.

### Return value

`OK`. `ERROR_TIME_LIMIT`: nothing changed. `ERROR_INTERRUPTED`. After an error `*count` is 0.

## b2h_bluetooth_search_close

### Synopsis

```c fragment
void b2h_bluetooth_search_close(B2hBluetoothSearch *search);
```

### Description

Ends the search. NULL does nothing.

## b2h_bluetooth_search_handle

### Synopsis

```c fragment
Handle *b2h_bluetooth_search_handle(B2hBluetoothSearch *search);
```

### Description

For [`res2h_wait`](res2h.md#res2h_wait), with `WAIT_READ`: ready means that something changed, and that
`b2h_bluetooth_search_list` won't wait. It doesn't become ready for the first list, which never waits. It is good until
the search is closed.

## b2h_bluetooth_pair

### Synopsis

```c fragment
Error b2h_bluetooth_pair(const char *address, B2hPairing **pairing);
```

### Description

Begins to pair with one that a search has found, and returns at once. `b2h_bluetooth_pair_next` tells how it goes. One
thread at a time uses the pairing.

One that can't type a number, such as a mouse, only pairs if it is `close`, or with the setting
`pair_without_number`. One that is paired and away can be paired again.

The pairing goes on in the kernel also if the program ends without `b2h_bluetooth_pair_close`.

### Return value

`OK`, and `*pairing`. After an error it is NULL.

| Error | When |
|---|---|
| `ERROR_NOT_FOUND` | no search has it: the search must be open |
| `ERROR_IN_USE` | another pairing that a program asked for is running |
| `ERROR_NO_MEMORY` | 8 are paired already, and this isn't one of them |
| `ERROR_BAD_REQUEST` | not an address, it is connected already, or the radio is off |

## b2h_bluetooth_pair_next

### Synopsis

```c fragment
typedef enum { B2H_PAIRING_RUNS, B2H_PAIRING_NUMBER,
               B2H_PAIRING_DONE, B2H_PAIRING_FAILED } B2hPairingState;

typedef struct {
    B2hPairingState state;
    char number[7];        /* to type on it, of NUMBER */
    char reason[64];       /* the kernel's sentence, of FAILED */
} B2hPairingStep;

Error b2h_bluetooth_pair_next(B2hPairing *pairing, B2hPairingStep *step,
                              uint32_t limit_ms);
```

### Description

The first call gives at once the step where the pairing is. Each later call waits until it is another one.

| `state` | |
|---|---|
| `B2H_PAIRING_RUNS` | it is running |
| `B2H_PAIRING_NUMBER` | `number` must be typed on the new keyboard, then Enter |
| `B2H_PAIRING_DONE` | paired, and kept |
| `B2H_PAIRING_FAILED` | `reason` says why, for a person to read |

After `DONE` or `FAILED` it gives the same again at once. A pairing takes at most 65 s. The reasons are those of
[Pairing](../internals/bluetooth.md#pairing), cut to 63 bytes.

### Return value

`OK`, and `*step`. `ERROR_TIME_LIMIT`: still the same step. `ERROR_GONE`: somebody removed the pairing.
`ERROR_INTERRUPTED`.

## b2h_bluetooth_pair_close

### Synopsis

```c fragment
void b2h_bluetooth_pair_close(B2hPairing *pairing);
```

### Description

Ends what `b2h_bluetooth_pair` began. NULL does nothing.

If the pairing is still running, it is **given up**. For one that was paired before and is being tried again, that also
**forgets the earlier pairing**: only a pairing that fails by itself keeps it. One that has ended, well or not, stays as
the kernel leaves it, also if the program didn't ask for the last step.

## b2h_bluetooth_pair_handle

### Synopsis

```c fragment
Handle *b2h_bluetooth_pair_handle(B2hPairing *pairing);
```

### Description

For [`res2h_wait`](res2h.md#res2h_wait), with `WAIT_READ`: ready means that something changed since the last step. The
step may still be the same: then `b2h_bluetooth_pair_next` with a limit of 0 gives `ERROR_TIME_LIMIT`. It is good until
the pairing is closed.

## b2h_bluetooth_paired

### Synopsis

```c fragment
Error b2h_bluetooth_paired(B2hBluetoothDevice *list, int most,
                           int *count);
```

### Description

Puts in `list` those that are paired, at most `most`, the oldest first, and in `*count` how many. There are at most 8.
`connected` is false for one that is off, asleep or too far: it connects by itself when it comes back.

One whose pairing is running or has failed isn't listed, even if it was paired before.

### Return value

`OK`. After an error `*count` is 0.

## b2h_bluetooth_forget

### Synopsis

```c fragment
Error b2h_bluetooth_forget(const char *address);
```

### Description

Removes a paired one, which is disconnected. Also removes one whose pairing is running, which gives it up, or has
failed.

### Return value

`OK`. `ERROR_NOT_FOUND`: it isn't paired.

## b2h_bluetooth_radio

### Synopsis

```c fragment
Error b2h_bluetooth_radio(bool on);
```

### Description

Turns the radio on or off, for the whole computer. It counts at once, and is kept through restarts. Off, all that is
connected goes away.

### Return value

`OK`.

## Example

Pairs with the first keyboard that a search finds:

```c fragment
B2hBluetoothSearch *search;
B2hBluetoothDevice list[16];
B2hPairing *pairing;
B2hPairingStep step;
int count = 0, i = 0;
Error e = b2h_bluetooth_search_open(&search);

if (e != OK)
    return e;
do {
    e = b2h_bluetooth_search_list(search, list, 16, &count, FOREVER);
    for (i = 0; i < count && list[i].kind != B2H_KEYBOARD; i++)
        continue;
} while (e == OK && i == count);
if (e == OK)
    e = b2h_bluetooth_pair(list[i].address, &pairing);
if (e == OK) {
    do {
        e = b2h_bluetooth_pair_next(pairing, &step, FOREVER);
        if (e == OK && step.state == B2H_PAIRING_NUMBER)
            show_number(step.number); /* "type 042317, then Enter" */
    } while (e == OK && step.state != B2H_PAIRING_DONE &&
             step.state != B2H_PAIRING_FAILED);
    b2h_bluetooth_pair_close(pairing);
}
b2h_bluetooth_search_close(search);
```

# b2h-wifi.h

Wi-Fi: the networks in range, joining one and forgetting one (`library/base2h/wifi.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`. What is below it, and can also be used by path: [Wi-Fi](../internals/net.md#wi-fi).

- [What holds for all](#what-holds-for-all)
- [Functions](#functions)
- [Example](#example)

## What holds for all

**Names.** The name of a network is given as it is, with its spaces, `/` and `~`. It has 1 to 32 bytes of UTF-8.

**Without Wi-Fi** all functions give `ERROR_FILE_NOT_FOUND`.

**Limits.** `limit_ms` is how long a function may wait: 0 only tries, `FOREVER` has no limit.

## Functions

- [b2h_wifi_search_open](#b2h_wifi_search_open), [b2h_wifi_search_list](#b2h_wifi_search_list),
  [b2h_wifi_search_close](#b2h_wifi_search_close), [b2h_wifi_search_handle](#b2h_wifi_search_handle)
- [b2h_wifi_join](#b2h_wifi_join), [b2h_wifi_forget](#b2h_wifi_forget)

## b2h_wifi_search_open

### Synopsis

```c fragment
Error b2h_wifi_search_open(B2hWifiSearch **search);
```

### Description

Begins a search for networks, which goes on until `b2h_wifi_search_close`, or the end of the program. One thread at a
time uses it.

### Return value

`OK`, and `*search`. After an error it is NULL.

## b2h_wifi_search_list

### Synopsis

```c fragment
typedef struct {
    char name[33];
    int signal;          /* dBm: -40 is strong, -90 almost nothing */
    bool needs_password;
} B2hWifiNetwork;

Error b2h_wifi_search_list(B2hWifiSearch *search, B2hWifiNetwork *list,
                           int most, int *count, uint32_t limit_ms);
```

### Description

Puts in `list` the networks in range, at most `most`, in no order of signal, and in `*count` how many. The first call
gives at once what there is, which may be none: the networks come in some seconds. Each later call waits until something
has changed, a signal too, and gives the whole list again.

A network goes away after 60 s without being heard. With the radio off there are none.

### Return value

`OK`. `ERROR_TIME_LIMIT`: nothing changed. `ERROR_INTERRUPTED`. After an error `*count` is 0.

## b2h_wifi_search_close

### Synopsis

```c fragment
void b2h_wifi_search_close(B2hWifiSearch *search);
```

### Description

Ends the search. NULL does nothing.

## b2h_wifi_search_handle

### Synopsis

```c fragment
Handle *b2h_wifi_search_handle(B2hWifiSearch *search);
```

### Description

For [`res2h_wait`](res2h.md#res2h_wait), with `WAIT_READ`: ready means that the networks changed, and that
`b2h_wifi_search_list` won't wait. It doesn't become ready for the first list, which never waits. It is good until the
search is closed.

## b2h_wifi_join

### Synopsis

```c fragment
Error b2h_wifi_join(const char *name, const char *password,
                    uint32_t limit_ms);
```

### Description

Joins a network, and returns once it is connected. The computer leaves the network that it was on, and goes back to it
if the new one can't be joined. The address comes a moment later. `password` NULL or `""` is an open network. To join a
known network again is to give it this password, or none; its fixed address stays. Once joined, it is saved, and the
computer joins it by itself.

A join takes up to 35 s. When the limit passes, or the wait is interrupted, **the joining goes on**, and nothing is
removed, since the network may have been known with an older password. To give it up, call `b2h_wifi_forget`.

A network that was never joined and failed stays known, as failed, until it is forgotten or joined.

### Return value

| Error | When |
|---|---|
| `ERROR_WIFI_WRONG_PASSWORD` | after 3 tries |
| `ERROR_WIFI_NOT_IN_RANGE` | not found, or it didn't answer |
| `ERROR_IN_USE` | another join of a new network or password isn't over |
| `ERROR_BAD_REQUEST` | a name or password that isn't right (a password has up to 63 bytes), or the radio is off |
| `ERROR_NO_MEMORY` | 32 networks are known already |
| `ERROR_TIME_LIMIT`, `ERROR_INTERRUPTED` | see above |

## b2h_wifi_forget

### Synopsis

```c fragment
Error b2h_wifi_forget(const char *name);
```

### Description

Removes a known network. If it is being joined, that is given up; if the computer is on it, it leaves it, and joins
another known one.

### Return value

`OK`. `ERROR_NOT_FOUND`: it isn't known. `ERROR_BAD_REQUEST`: no network has such a name.

## Example

Waits 5 s for networks, and joins the first open one:

```c fragment
B2hWifiSearch *search;
B2hWifiNetwork list[16];
int count = 0;
Error e = b2h_wifi_search_open(&search);

if (e != OK)
    return e;
b2h_wifi_search_list(search, list, 16, &count, 0);
while (b2h_wifi_search_list(search, list, 16, &count, 5000) == OK && count == 0)
    continue;
b2h_wifi_search_close(search);
for (int i = 0; i < count; i++)
    if (!list[i].needs_password)
        return b2h_wifi_join(list[i].name, NULL, FOREVER);
```

# b2h-random.h

Random bytes, from the computer's random number generator (`library/base2h/random.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

## What holds for all

Errors are the kernel's [`Error`](../user/api.md#errors).

## Functions

- [b2h_random](#b2h_random)

## b2h_random

### Synopsis

```c fragment
Error b2h_random(void *to, size_t size);
```

### Description

Fills all `size` bytes of `to`.

### Return value

`OK`. After an error what is in `to` isn't to be used.

## Example

A die, which returns 1 to 6:

```c
#include "base2h/base2h.h"

int main(void)
{
    unsigned char byte;

    do {
        if (b2h_random(&byte, 1) != OK)
            return 0;
    } while (byte >= 252); /* or 1 to 4 would come more often */
    return byte % 6 + 1;
}
```

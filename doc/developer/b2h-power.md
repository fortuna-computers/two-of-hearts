# b2h-power.h

The computer's power (`library/base2h/power.h`).

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`.

## What holds for all

Errors are the kernel's [`Error`](../user/api.md#errors).

## Functions

- [b2h_power_restart](#b2h_power_restart)
- [b2h_power_off](#b2h_power_off)

## b2h_power_restart

### Synopsis

```c fragment
Error b2h_power_restart(void);
```

### Description

Restarts the computer. **It returns, and the computer restarts soon after**: the programs are then stopped and the cards saved. A program that has something to save does it before the call.

### Return value

`OK`. `ERROR_NO_MEMORY`.

## b2h_power_off

### Synopsis

```c fragment
Error b2h_power_off(void);
```

### Description

Turns the computer off. **It returns, and soon after the programs are stopped and the cards saved**, as with `b2h_power_restart`. The
Nano can't cut its own power: the monitor then says that it can be turned off, and the reset button starts the
computer again. The emulator ends.

### Return value

`OK`. `ERROR_NO_MEMORY`.

## Example

Restarts the computer:

```c
#include "base2h/base2h.h"

int main(void)
{
    return b2h_power_restart() == OK ? 0 : 1;
}
```

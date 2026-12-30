# stored.h

The computer's NVRAM, for the kernel's modules (`kernel/stored.h`).

Only one module can hear of the devices of a type, and more than one needs the NVRAM. So this small one does, and the
others call it. It finds the device, and tries again if its driver had to be restarted. Of the values it knows nothing:
their names, sizes and errors are those of [nvram.h](drivers.md#nvramh). Only the first NVRAM is used.

| Value | Of |
|---|---|
| `secrets-key` | [`/settings/secrets`](settings.md#the-secrets) |
| `bt-paired` | [bluetooth](bluetooth.md#in-the-nvram): what is paired |

- From threads only, and never from a driver's events, since a call may wait for a restart.
- Programs can't reach it.

## Functions

### stored_get

```c fragment
Error stored_get(const char *name, void *to, size_t size, size_t *got);
```

As [`nvram_get`](drivers.md#nvram_get). `ERROR_GONE`: the computer has no NVRAM, or its driver failed.

### stored_set

```c fragment
Error stored_set(const char *name, const void *from, size_t size);
```

As [`nvram_set`](drivers.md#nvram_set), and `ERROR_GONE`.

### stored_remove

```c fragment
Error stored_remove(const char *name);
```

As [`nvram_remove`](drivers.md#nvram_remove), and `ERROR_GONE`.

### stored_init

```c fragment
void stored_init(void);
```

Registers for the devices. [`MODULE`](resolver.md#module) has the kernel call it.

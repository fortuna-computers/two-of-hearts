# Drivers

What all drivers share, and the interface of each device type. What it does: `doc/internals/drivers.md`. Why it is so: DECISIONS "Drivers: device types, layers and restarts (5.2)" and the entries on each type; `design.md` "Drivers".

## Code map

| File | What it has |
|---|---|
| `kernel/driver.h` | The interface: errors, `Driver`, `Device`, `DeviceEvents`, and the calls for the platform, the drivers and the modules |
| `kernel/driver.c` | The thread "drivers": starts, stops, restarts and their steps, and the requests of other threads |
| `kernel/device.c` | Devices that come and go, and the calls to them; the modules' table |
| `kernel/driver_internal.h` | Shared by those two only |
| `kernel/devices/*.h` | Each type's two structs, calls and events |
| `platform/pc/drivers.c` | The emulator's list of drivers |
| `test/kernel/drivers.c` | Everything with fake drivers, in one start and one stop |
| `test/kernel/drivers-empty.c`, `drivers-early-stop.c` | An empty list; stop before start |
| `test/kernel/devices.c`, `devices-network.c`, `devices-other.c`, `devices.h` | The device types' headers, with a fake driver and module for each |
| `test/pc/misuse.c` | What must end in a kernel crash |

## Decisions

- **2026-12-25, The driver below is tried before giving up.** (Andre.) A driver that asks for a restart again within 60 s has the driver below restarted too, one further down each time, and fails only after the last. Why: a stuck I2C bus could fail the codec without ever being restarted. Replaces the rule of 5.2a's plan. A restart by hand (`driver_restart`) begins the steps anew.
- **2026-12-25, A restart by hand and the restart's reach.** A restart covers every driver that uses the restarted one, also the failed ones. `driver_restart` returns a failed start's error instead of going further down: the person asked for that one driver.
- **2026-12-25, Mistakes in using the drivers crash the kernel.** A list where a driver comes before the one it uses, a second `drivers_start`, or a module registered after it. The thread "drivers" never ends, so that waking it is always safe.
- **2026-12-25, `DEVICE_CALL` and `DEVICE_EVENT`** (`kernel/driver.h`) make the inline functions, so the cast from the common struct is written once. Any call a driver leaves NULL answers `ERROR_NOT_SUPPORTED`, not only an optional one; a module must give all its event functions.
- **2026-12-25, Callers' mistakes the approved comments left open** (a volume above 100, an NVRAM name or value of a wrong size, an I2C exchange over 4096 bytes, an unknown network interface or screen mode) are `ERROR_BAD_REQUEST`, so they never restart a driver.

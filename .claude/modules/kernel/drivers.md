# Drivers

What all drivers share, and the interface of each device type. What it does: `doc/internals/drivers.md`. Why it is so: DECISIONS "Drivers: device types, layers and restarts (5.2)" and the entries on each type; `design.md` "Drivers".

## Code map

| File | What it has |
|---|---|
| `kernel/driver.h` | The interface: errors, `Driver`, `Device`, `DeviceEvents`, and the calls for the platform, the drivers and the modules |
| `kernel/driver.c` | The thread "drivers": starts, stops, restarts and their steps, and the requests of other threads |
| `kernel/device.c` | Devices that come and go, and the calls to them; the modules' table |
| `kernel/driver_internal.h` | Shared by those two only |
| `kernel/devices/screen.h`, `keyboard.h`, `mouse.h`, `disk.h`, `serial.h` | Each type's two structs, calls and events |
| `platform/pc/drivers.c` | The emulator's list of drivers |
| `test/kernel/drivers.c` | Everything with fake drivers, in one start and one stop |
| `test/kernel/drivers-empty.c`, `drivers-early-stop.c` | An empty list; stop before start |
| `test/kernel/devices.c`, `devices.h` | The device types' headers, with a fake driver and module for each |
| `test/pc/misuse.c` | What must end in a kernel crash |

# Nano: the driver `usb` (5.7b)

Goal: the USB-A port works inside the OS: `usb` finds keyboards and mice, reads their reports, and can be stopped and started. No keys reach the kernel yet (5.7c). **It ends with a report to Andre**, before 5.7c.

Needs the hub in the Nano's USB-A port, with the keyboard and mouse of 2.5b on it: plugged in (Andre, 2026-12-27). After 3.7a2.

Decisions: `modules/kernel/drivers.md` "USB keyboard and mouse (5.7)". Facts measured in 2.5b: `design.md` "Slow devices behind a hub". What the library does, below, was read in the source of `espressif/usb` 1.7.0 and `usb_host_hid` 1.3.0; stopping was never tried.

## Libraries

- `idf_component.yml` with `espressif/usb` `==1.7.0` and `espressif/usb_host_hid` `==1.3.0`, beside the `CMakeLists.txt` of both IDF projects: one file, and a symbolic link in the other. `dependencies.lock` is committed.
- `platform/nano/sdkconfig.defaults`: `CONFIG_USB_HOST_HUBS_SUPPORTED=y`, `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=1024` (reasons in `bringup/usb-host/sdkconfig.defaults`). `NANO_REQUIRES` gets `esp_hal_usb`.
- The library `hid-host` prints errors at every unplugging, which are normal: `esp_log_level_set("hid-host", ESP_LOG_NONE)`. Ours goes to the log instead.

## Files

- `platform/nano/usb-port.c`: the port. Installing, powering, the two bits, and stopping.
- `platform/nano/usb.c`: the interfaces and the `Driver usb_driver` (`DEVICE_NONE`, name `usb`).
- `platform/nano/usb.h`: for these two, and what 5.7c calls.

`drivers.c` lists `&usb_driver`.

## Threads

All made with `thread_create`, so on core 0, where the library's interrupt and registers must stay.

| Thread | Priority | What it does |
|---|---|---|
| `usb-library` | normal | `usb_host_lib_handle_events` |
| `usb-hid` | normal | `hid_host_handle_events`; install with `create_background_task` false. Its callbacks bring the reports |
| `usb` | high | everything that waits for an answer: opening, protocol, lights, closing |

- **No request in a callback**: `usb-hid` also ends the requests, so it would wait for itself. The callbacks only queue work for `usb`.
- **Why `usb` is above `usb-hid`**: when a request ends, `usb` runs at once and leaves the library's structs before `usb-hid` can free them for a device that is gone. So no other thread ever makes a request.
- `usb` sleeps in `usb_host_client_handle_events` of a client of our own, which also tells it of every new device; `usb_host_client_unblock` wakes it for queued work.
- `usb_lock` covers the table of interfaces. Never held during a request or a wait.

## Starting

As `usb_port_start` of `bringup/usb-host/main/usb_port.c`: install with `root_port_unpowered`, both clients, the timer of 10 ms that puts the full-speed bit back (it worked 10 times out of 10), both bits, power. It returns without waiting for devices.

## A new device

- Our client opens it and reads its configuration. If it has no interface that declares itself a keyboard or mouse (class HID, boot subclass, protocol 1 or 2): `usb: ignored NAME`, once. A hub isn't seen by clients.
- `HID_HOST_DRIVER_EVENT_CONNECTED` for each of those interfaces: `hid_host_device_open`; the boot protocol for a keyboard, the normal one for a mouse; `set_idle` 0 for a keyboard; for a mouse, its description. Other interfaces are never opened.
- A failed protocol or idle request isn't fatal: some devices refuse them. A mouse without a description is ignored, with a line in the log.
- The name: the product's text in UTF-8, spaces trimmed; if empty, `USB keyboard 046d:c341`.
- The device may leave at any moment of this. Then: forget it, without an error.

## Reading and closing

- `usb_reports_start(interface)` and `usb_reports_stop(interface)`: `hid_host_device_start` and `_stop`. Stopping also cleans the endpoint after a failed transfer, which is what a restart of the driver above needs.
- **Never `hid_host_device_close` for a device that is still plugged in**: the library forgets the interface, and it can't be opened again until it is unplugged. Close only after `HID_HOST_INTERFACE_EVENT_DISCONNECTED`, which needs that second close.
- In this task `usb` starts the reports itself and only counts them.

## Stopping

In this order, each wait with a limit, 3 s in all:

1. Stop and delete the timer.
2. `usb_host_lib_set_root_port_power(false)`. Every device then goes away as if unplugged; `usb` makes the second closes.
3. `hid_host_uninstall`, which refuses with `ESP_ERR_INVALID_STATE` while it has a device: again every 10 ms. It ends the thread `usb-hid`.
4. Our client: deregister, and the thread `usb` ends.
5. `usb_host_device_free_all`, and wait for `USB_HOST_LIB_EVENT_FLAGS_ALL_FREE` if it returns `ESP_ERR_NOT_FINISHED`.
6. End `usb-library` with `usb_host_lib_unblock`: `usb_host_uninstall` refuses while it is inside or has flags left.
7. `usb_host_uninstall`.

If the limit passes, the log says at which step, the rest stays as it is, and every later `start` answers `ERROR_NO_ANSWER`: only a restart of the computer helps.

## Values

`devices` (with the hubs), `speed_bit_lost`, and the list `interfaces`: name, kind, reports, errors. In `doc/internals/parts.md`'s way.

## Steps

1. The build with the libraries, start, and new devices in the log.
2. Interfaces, reports and values. `show usb` over `scripts/pc-link.py --nano`.
3. Stopping, then the test.
4. Put the mouse's real description, and one report of each device, into `test/pc/hid.c` if 5.7a is done; otherwise in this plan's report and in the plan of 5.7a.

If step 3 can't be made to work in the way above, stop and report: the choice of library is then Andre's again.

## Test: `test/nano/usb.c`

In `test/tests.txt`: `usb`, `fresh`. It passes also with nothing plugged in.

- Starts only `usb`, waits until the number of interfaces is the same for 2 s, then restarts it 3 times. Each time: the same interfaces come back within 5 s, and the free internal RAM (`heap_caps_get_free_size`) is that of the first round, within 1 KB.
- With an argument, `usb:20`, that many times, and it fails if there is no keyboard or no mouse. By hand.

Then all of the board's tests, and `make test`.

## The report to Andre

Whether 20 restarts worked, how long a stop and a start take until the keyboard is back, the internal RAM, and any line of the library in the log.

## Documents

- `doc/internals/nano.md`: a section "USB": the port, its speed, the threads, what is ignored, the values, the first build's download. "So far there are no drivers" goes, if it is still there.
- `modules/kernel/drivers.md`, Code map. `design.md` "Slow devices behind a hub", "For the driver": what stopping showed.
- OPEN_QUESTIONS "Setting the USB port's bits ourselves": the new file's name.

## Open

- A few errors inside the library end in `abort`, so a kernel crash: no memory while a device is being added is one (`hid_host_device_init_attempt`). Provisional: accepted.
- The same function closes a handle it never got if the device leaves before it is opened. If plugging and unplugging fast crashes the kernel, look there first.

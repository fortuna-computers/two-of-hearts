# A keyboard and a mouse through a hub (2.5b)

**Goal:** USB devices work on the Nano's USB-A port: a keyboard alone, then a keyboard and a mouse behind a hub, also after unplugging. First use of this port: after step 3, stop if the keyboard alone doesn't work, and report to Andre.

## Decisions

`DECISIONS.md`, "USB host software in the tests: Espressif's (2.5)" and "How USB is tested (2.5)".

## What the board and the library impose

Read in `espressif/usb` 1.7.0, `usb_host_hid` 1.3.0 and IDF 6.1.1; nothing tried yet.

- **Behind a high-speed hub, keyboards and mice are refused** (`hub.c:411`, no transaction translator). The port must run at full speed.
- **`usb_host_config_t.fsls_only` fails on IDF 6.1.1** with `ESP_ERR_NOT_SUPPORTED`: `hcd_dwc.c` needs `USB_DWC_HAL_INIT_HAS_CONFIG`, which is only in IDF's `release/v6.1` branch (commit c4c6479bf3). Leave it false. That commit sets one bit before each port reset, `usb_dwc_ll_hcfg_set_fsls_supp_only()` (`hal/usb_dwc_ll.h`), and 6.1.1 has that function.
- **Our way:** install with `root_port_unpowered = true`, set the bit on `USB_DWC_LL_GET_HW(0)` (the high-speed controller, the USB-A port), then `usb_host_lib_set_root_port_power(true)`.
- **The bit may be lost** when a device leaves the port: the library then soft-resets the controller (`hcd_dwc.c:1834`). Whether that clears it is not known. So a 10 ms `esp_timer` looks at `hcfg_reg.fslssupp`, sets it again if it is clear, and counts how often. The library waits 250 ms after a connection before the reset that decides the speed, so 10 ms is soon enough.
- The register is also changed by the library, in its interrupt and its tasks. Read and set it inside a critical section, with everything (install, library tasks, timer) on core 0, or a change of theirs could be undone.
- Hubs are off by default: `CONFIG_USB_HOST_HUBS_SUPPORTED=y`. A configuration descriptor over 256 bytes is refused: `CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE=1024`.
- `usb_host_hid` gives one handle per HID interface: a keyboard with media keys, or a wireless dongle, has several.

## Steps

New firmware `bringup/usb-host`. Don't change the other test folders.

1. **Project files** as in `bringup/sd`, and `main/idf_component.yml` with `espressif/usb: "==1.7.0"` and `espressif/usb_host_hid: "==1.3.0"`. Commit the `dependencies.lock` that the build creates; `managed_components/` is already ignored. The options above go in a `sdkconfig.defaults` of the folder; the Makefile passes only `sdkconfig.common`, so in `CMakeLists.txt`, before `project.cmake`, set `SDKCONFIG_DEFAULTS` with both files, the common one first (as the plan `c6.md` explains). If `MINIMAL_BUILD` leaves out something needed, drop it here.
2. **`usb_port.c`, `usb_port.h`:** install, the bit and its timer, port power, the library's event task, and the count of times the bit was lost. A client of its own opens each new device to print its address, VID:PID, product name, speed and parent (`usb_host_device_info()`), then closes it.
3. **`hid.c`, `hid.h`:** opens every HID interface and queues its events (connected, report, gone, error) for the main task; callbacks only queue. HID calls that send requests are made outside the callbacks.
   - Keyboard (subclass 1, protocol 1): `hid_class_request_set_protocol()` to boot, `hid_class_request_set_idle()` to 0. A report is 8 bytes: modifiers, a reserved byte, up to 6 keys. Print presses and releases by HID usage number, with the letter for A-Z.
   - Caps Lock pressed: send the light with `hid_class_request_set_report()` (output report, 1 byte, bit 1).
   - Mouse (protocol 2): the report protocol. Print the raw bytes, and the report descriptor once in hex. Read the fields from the descriptor only as far as needed to find buttons, X, Y and wheel, including a report ID; if that fails, only the raw bytes, and say so.
   - Other interfaces: raw bytes only.
4. **`main.c`:** asks for one step at a time in the log, `STEP n: ...`, and goes on when the board has seen it, or fails after 60 s. After a failed step, go on with the next one when that makes sense.
   1. Keyboard straight in the port: found, name, speed.
   2. Press A, Shift, Enter and an arrow, in any order; then Caps Lock twice.
   3. Hold A+S+D together: three keys in one report.
   4. Keyboard out, hub in with nothing on it.
   5. Keyboard, then mouse, on the hub: both found. Repeat a key.
   6. Mouse: left, right, up, down, both buttons, wheel both ways.
   7. Type while moving the mouse, for 10 s: reports from both, no transfer error.
   8. Three times: unplug and replug the mouse, then the keyboard, then the whole hub. A report from each device after each.
5. `RESULT: ok` if every step passed. Print the lost-bit count and the free internal RAM before and after step 8 (a leak would show there).

## Tests

`make build`, `flash`, then `make log T=usb-host WAIT=900` (hold `TEST.lock` while it runs). **Andre is needed for all of it**, with a hub, a wired keyboard and a wired mouse (or ones with their own USB dongle). Tell him the steps before starting.

1. `RESULT: ok`. Ask him whether the Caps Lock light followed the key.
2. Start once with the hub and both devices already plugged in: all found.
3. The reason for the bit: build once without it (not committed) and plug in the hub with the keyboard. Expected: "transaction translator (TT) is not supported" if the hub is a high-speed one. If the hub is full-speed only, the bit proves nothing here: say so.

If the port has no power, or nothing connects: check first that the 5 V reach the USB-A port (ask Andre, multimeter), and report. Don't change to another library.

## When done

- `.claude/design.md`, "Slow devices behind a hub": the results, "measured": the hub's and devices' names, whether the bit was lost and when, the RAM used.
- `OPEN_QUESTIONS.md`: remove "Setting the full-speed bit ourselves" only when an IDF release has `fsls_only`; until then add what was found. Add: does the OS use these libraries too? With Claude's pick from the results.
- No `doc/` pages. Move 2.5b to `TASKS_DONE.md` and delete this plan, in the same commit.

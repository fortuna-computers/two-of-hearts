# The Nano's I2C bus (5.4a)

Goal: the driver `i2c_bus` on the Nano, for the drivers above it (codec, monitor's EDID) and, later, for programs (7.21). The Nano's first driver. After 3.7a2: its test goes in the one test build.

Decisions: `modules/kernel/drivers.md` "The Nano's I2C bus, RTC and NVRAM (5.4)". The interface: `kernel/devices/i2c.h`, `doc/internals/drivers.md` "i2c.h". Hardware: `design.md` "Monitor DDC" and the drive strength of the I2S pins above it.

## Facts, read in IDF 6.1.1 (nothing tried but what `bringup/ddc` uses)

- `driver/i2c_master.h`, component `esp_driver_i2c` (add to `NANO_REQUIRES`). `trans_queue_depth` 0: each call waits for its end. SDA GPIO 7, SCL GPIO 8, `glitch_ignore_cnt` 7, no internal pull-ups, as in `bringup/ddc/main/bus.c`.
- **A read buffer must be in internal RAM**, or the call answers `ESP_ERR_INVALID_ARG` (`i2c_master.c:1323,1351`). Ours are usually in PSRAM: read into a piece from `heap_caps_malloc(size, MALLOC_CAP_INTERNAL)`, then copy. Without memory, `ERROR_NO_MEMORY`.
- **A refused byte and a timeout give the same error**, `ESP_ERR_INVALID_RESPONSE` (`:726`). `i2c_master_probe` does tell them apart: `ESP_ERR_NOT_FOUND` or `ESP_ERR_TIMEOUT`. It always runs at 100 kHz.
- One device handle is enough: `i2c_master_device_change_address`. With an address above 0x7F it returns without giving the bus's lock back (`:1438`), so check the address first.
- `i2c_del_master_bus` refuses while a device is attached: remove it first.
- `i2c_master_bus_reset` sends the clock pulses that free a chip stopped in the middle of a reading.

## The code: `platform/nano/i2c_bus.c`

- `I2cDriver i2c_bus_driver`: name `i2c_bus`, type `DEVICE_I2C`, one device, "I2C bus". First in `platform/nano/drivers.c`.
- In `platform/nano/nano.h`, for the drivers above (they also name it in `uses` if they can't work without it):
  `Error i2c_bus_exchange(uint8_t address, const void *out, size_t out_size, void *in, size_t in_size);`
  The driver's `exchange` only calls it. `ERROR_GONE` while the driver is stopped.
- One `Lock` covers the bus and its handles: one exchange at a time, and `stop` waits for it.
- An exchange:
  1. `ERROR_BAD_REQUEST`: an address above 0x7F, a size above `I2C_SIZE_MAX`.
  2. Both sizes 0: `i2c_master_probe`. Otherwise transmit, receive or transmit_receive, at 100 kHz, `scl_wait_us` 20000, with a limit of the time that the bytes take (90 us each) plus 50 ms.
  3. If it failed, in this order: it took longer than its bytes plus 10 ms, or a line is low: `ERROR_NO_ANSWER`. Otherwise probe the address: a timeout is `ERROR_NO_ANSWER`, anything else `ERROR_I2C_NOBODY` (nobody there, or a byte refused).
  4. `ERROR_NO_ANSWER` is logged with the address and both lines' levels.
- `start`: free the lines with 9 clocks and a stop, as `release_bus` in `bringup/ddc/main/bus.c`; if SDA was held low and is free now, log it. If a line is still low, log which one and its GPIO, "held low: a chip, the monitor or its cable", and answer `ERROR_NO_ANSWER`. No look for shorts: that is the bring-up's. Then the bus, the device handle and `device_add`.
- `stop`: handle and bus deleted, pins back to inputs.
- The action `scan`: asks every address from 0x08 to 0x77 and answers with those there, such as `0x18 0x50`, or `nobody`. If the line gets too long for the answer, the log has all. A bus error ends it. Addresses only: names of chips are the drivers' business.

## Tests

`test/nano/i2c.c` (`i2c`, `fresh`), through a module's `I2cEvents` as `test/pc/rtc.c` does with its own, with `drivers_start(platform_drivers)`:
- The codec: 0x18, registers 0xFD and 0xFE are 0x83 and 0x11. Read one by one, 1000 times.
- With the buffers in PSRAM and in internal RAM.
- Both sizes 0: `OK` at 0x18, `ERROR_I2C_NOBODY` at 0x2A. A read, a write and both at 0x2A: `ERROR_I2C_NOBODY`, and the driver's count of errors and restarts doesn't move.
- 0x80 and 4097 bytes: `ERROR_BAD_REQUEST`.
- 4096 bytes read from the codec: `OK`, and in less than 0.6 s. What they are doesn't matter. Never write to the codec's registers here, except the number of the register to read.
- Two threads at once, 500 readings each, all right.
- Stuck: the test takes GPIO 7 from the bus and drives it low (`gpio_reset_pin`, output, 0). An exchange answers `ERROR_NO_ANSWER` within 1 s. `driver_restart` takes the pin back, and the codec answers.
- `scan` has 0x18. The monitor's 0x50 may be there or not.
- `i2c_bus_exchange` after `driver` stop: `ERROR_GONE`.

If the codec doesn't answer at all, stop and report to Andre: the wiring may have changed.

By hand, for Andre, not needed for the commit: SCL to ground on the Qwiic connector, then `do i2c_bus restart`: the log names the line; without the wire, another restart brings it back.

## Documents

- `doc/internals/nano.md`: "So far there are no drivers" goes; a section "I2C bus": pins, speed, one exchange at a time, a stuck bus, `scan`, how a driver uses it. The start's log in "Building and running".
- `modules/kernel/drivers.md`: the Code map gets the files.
- `design.md` "Monitor DDC": nothing changes.

Size: about 250 lines, tests included.

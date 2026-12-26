# Tasks done

The done tasks of `TASKS.md`, as a checklist under the same section headings.

### 1. Design

- [x] 1.3 OS design: resources, driver standard, processes and isolation, POSIX layer (finished 2026-12-22; `.claude/design.md`, `.claude/DECISIONS.md`, `.claude/modules/kernel/posix.md`).

### 2. Hardware bring-up

- [x] 2.1 Build, flash and log on the Nano: `bringup/` (Makefile, `log.py`, `sdkconfig.common`) and its first test, `bringup/board`; results in `.claude/design.md` "Clock and memory"; done 2026-12-23.
- [x] 2.2a VGA sync: Andre's monitor recognizes 800x600 at 60 Hz with only HSYNC and VSYNC connected, `bringup/vga-sync`; results in `.claude/modules/kernel/video.md` "Bring-up"; done 2026-12-23.
- [x] 2.2b VGA picture at 800x600 in RGB332, with a check of the 12 color lines for shorts and open lines, `bringup/vga-picture`; results in `.claude/modules/kernel/video.md` "Bring-up"; done 2026-12-23.
- [x] 2.2c1 VGA with the 12-bit palette, looked up by the CPU, and its cost with nothing else running, `bringup/vga-palette`; results in `.claude/modules/kernel/video.md` "Bring-up"; done 2026-12-23.
- [x] 2.2c2 The palette under memory load: framebuffer in PSRAM against SRAM, a second palette in a window, writing to flash and restarting the video, `bringup/vga-palette`; the framebuffer goes in PSRAM; results in `.claude/modules/kernel/video.md` "Bring-up" and "Decisions"; done 2026-12-23.
- [x] 2.2d1 The widescreen signal on Andre's Dell P2422H: 960x540 with half of the 1080p timing, pixel clock from the APLL; 848x480 at 32 MHz as the fallback, `bringup/vga-wide`; results in `.claude/modules/kernel/video.md` "Modes" and "Bring-up"; done 2026-12-23.
- [x] 2.2d2 The palette's cost at 960x540 with the pixel clock from the APLL: within 90% of the time with copies of PSRAM at up to 9 MB/s, `bringup/vga-wide-palette`; results in `.claude/modules/kernel/video.md` "Modes", "Palette" and "Bring-up"; done 2026-12-23.
- [x] 2.2e Rectangle copies (2D-DMA) and fills (PPA) of 8-bit pixels during the 960x540 video, against the CPU: right, and within 90% of the time at up to 18 MB/s in pieces of 256x16, `bringup/vga-rect`; results in `.claude/modules/kernel/video.md` "Bring-up" and `.claude/design.md` "Window manager"; done 2026-12-23.
- [x] 2.3a microSD alone: mount, write, read and check a 16 MB file at 20 and 40 MHz on 4 lines, `bringup/sd`; writes need a lower drive strength than IDF's; results in `.claude/design.md` "Storage"; done 2026-12-23.
- [x] 2.3b microSD together with the 960x540 video: they don't disturb each other once the code runs from PSRAM, set in `bringup/sdkconfig.common`, `bringup/sd-video`; results in `.claude/modules/kernel/video.md` "Bring-up" and `.claude/design.md` "Storage"; done 2026-12-23.
- [x] 2.4a The ESP32-C6 answers over SDIO, three resets in a row, with a firmware older than 1.0.0 that doesn't tell its version, `bringup/c6`; results in `.claude/design.md` "Radio", the update in `.claude/OPEN_QUESTIONS.md`; done 2026-12-23.
- [x] 2.4b1 The C6 runs `esp_hosted` 3.1.0 with Wi-Fi and Bluetooth LE, sent by the P4 over SDIO in 10.7 s, `bringup/c6-firmware` (the C6's program) and `bringup/c6-update` (the sender, which sends nothing if the version is already right); results in `.claude/design.md` "Radio"; done 2026-12-24.
- [x] 2.4b2 Wi-Fi through the C6: finds the network, connects three times in a row and exchanges data with the Raspberry Pi at over 3 MB/s each way with no wrong byte, `bringup/wifi` and `make wifi` (the network's name and password in `bringup/wifi/network.txt`, which git ignores); results in `.claude/design.md` "Radio"; done 2026-12-24.
- [x] 2.5a The Type-C port at 3 Mbit/s: no errors, 300 KB/s each way, checked with numbered blocks, `bringup/serial` and `make serial`; flashing at 3 Mbit/s is now the default in `bringup/Makefile`; results in `.claude/design.md` "USB"; done 2026-12-23.
- [x] 2.6a Sound through the ES8311 and the speaker, clean from three clocks and with no gaps, checked with the board's microphone and by Andre's ear, `bringup/sound`; the pick is 160 MHz at 48,000 samples/s (`.claude/OPEN_QUESTIONS.md`); results in `.claude/design.md` "Audio"; done 2026-12-24.
- [x] 2.6b Sound together with the 960x540 video and the microSD card being read: no gaps, video within 77% of its time, once the I2S pins have the weakest drive strength, `bringup/sound-video`; results in `.claude/modules/kernel/video.md` "Bring-up" and `.claude/design.md` "Audio"; done 2026-12-24.
- [x] 2.9a The P4's clock doesn't survive its reset line: held low for 5 s, the counter restarts, with the automatic battery switch or without it, so a cell probably can't keep the time on the unmodified Nano (a real power-off wasn't tried), `bringup/clock` (`reset_test.py` runs the test from the PC); results in `.claude/design.md` "Clock battery"; done 2026-12-24.

### 5. Kernel drivers (ESP32-P4) and interfaces

- [x] 5.1a The platform interface on the Nano, over FreeRTOS, `platform/nano`: the kernel starts and logs on the cable (`make nano`, `nano-flash`, `nano-log`), and the platform and kernel tests run there, chosen and timed from the PC (`make nano-test`), `test/nano` and `scripts/nano.py`; described in `doc/internals/nano.md`; done 2026-12-25.
- [x] 5.1b Kernel crashes on the Nano: faults, stack overflows, IDF's aborts and blocked interrupts end as `kernel_crash`, with the thread, the functions and the registers, `platform/nano/fault.c`; `scripts/nano.py` turns the addresses into names; tested in `test/nano/crash.c`; described in `doc/internals/nano.md` "Crashes"; done 2026-12-25.
- [x] 5.2a The drivers' common part: the list, start and stop, devices that come and go, restarts step by step after a failure, `kernel/driver.h`, `driver.c` and `device.c`, tested with fake drivers in `test/kernel/drivers.c`; described in `doc/internals/drivers.md`; done 2026-12-25.
- [x] 5.2b The headers of screen, keyboard, mouse, disk and serial, `kernel/devices/`: what each driver and module fills in, and one inline function for each call and event; tested with fakes in `test/kernel/devices.c`; described in `doc/internals/drivers.md`; done 2026-12-25.
- [x] 5.2c The headers of sound, network, Wi-Fi, Bluetooth, RTC, NVRAM and I2C, `kernel/devices/`, with their errors in `kernel/driver.h`; tested with fakes in `test/kernel/devices-network.c` and `devices-other.c`; described in `doc/internals/drivers.md`; done 2026-12-25.

### 6. Emulator and its kernel drivers

- [x] 6.1a The platform interface (threads, locks, time, memory, console, restart, halt), `kernel/platform.h`, and its version on Linux threads, `platform/pc`, with tests the Nano can run too, `test/platform`; described in `doc/internals/platform.md`; done 2026-12-25.
- [x] 6.1b The emulator: the kernel as a Linux program (`make run`), with the log (`kernel/log.c`), kernel crashes and faults with the functions that led to them, Ctrl-C, restart, and a locked folder for each emulator, `platform/pc`; described in `doc/internals/emulator.md` and `kernel-log.md`; done 2026-12-25.
- [x] 6.2a Programs on the PC: the platform calls that load a program, run it, stop it even when stuck, and tell where it crashed (`code_load`, `code_unload`, `code_run`, `code_stop`, `code_owns_memory`), `platform/pc/code.c`, with test programs in `test/programs`; tested in `test/pc/code.c` and `stuck.c`; described in `doc/internals/platform.md`; done 2026-12-26.
- [x] 6.2b The list of programs, `kernel/program.c`, and the numbered kernel calls exit, sleep and log, `kernel/calls.c`, every number documented and checked by `test/pc/calls.sh`; `make run PROGRAM=hello`, `platform/pc/start-program.c`; tested in `test/kernel/programs.c`, `test/pc/stuck.c` and `emulator.sh`; described in `doc/internals/calls.md` and `kernel-programs.md`; done 2026-12-26.
- [x] 6.3a The emulator's screen, only in memory, `platform/pc/screen.c`, and screenshots as PNG of a running emulator (`make screenshot`), `platform/pc/screenshot.c`; tested in `test/pc/screen.c` and `screenshot.sh`; described in `doc/internals/emulator.md`; done 2026-12-25.
- [x] 6.3b The emulator's window, optional and with SDL3 (`make run WINDOW=1`), `platform/pc/window.c`, with keyboard and mouse drivers that exist without it too, `platform/pc/input.c`; after a kernel crash the last picture stays, and the screen has its crash call; tested in `test/pc/input.c`, `window.sh` and `crashes.sh`; described in `doc/internals/emulator.md`; done 2026-12-25.
- [x] 6.4 The emulator's SD card as an image file (`make run CARD=<file>`), sectors only, taken out by moving the file, `platform/pc/disk.c`; tested in `test/pc/disk.c` and `emulator.sh`; described in `doc/internals/emulator.md` "SD card"; done 2026-12-25.
- [x] 6.6a The emulator's clock and NVRAM, kept in its folder (the PC's time plus a difference; one file for each value), `platform/pc/rtc.c` and `nvram.c`; tested in `test/pc/rtc.c` and `nvram.c`; described in `doc/internals/emulator.md` "Clock and NVRAM"; done 2026-12-25.
- [x] 6.6b The emulator's sound, with the Nano's format and pace: on the PC's speakers with the window, silent without it, and into a WAV file (`make run SOUND_FILE=<file>`), `platform/pc/sound.c` and `speaker.c`; tested in `test/pc/sound.c`, `window.sh` and `emulator.sh`; described in `doc/internals/emulator.md` "Sound"; done 2026-12-25.

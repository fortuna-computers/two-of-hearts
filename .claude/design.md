# Two of Hearts

## Goals (Andre, 2026-12-22)

- Everything Ace of Clubs has (`../ace-of-clubs/FEATURES.md`).
- 800x600 graphics with 256 colors, paletted.
- Bluetooth keyboard and mouse.
- A better OS: better design, and more compatible with POSIX through a POSIX layer.
- Transparency and PC interoperability: over USB, Claude can do everything a user can.
- The computer can act as a dumb terminal for an external FTDI or UART (RX/TX).
- The same development workflow as Ace of Clubs.

## Hardware: Waveshare ESP32-P4-Nano

From Waveshare's documentation and schematic (https://files.waveshare.com/wiki/ESP32-P4-NANO/ESP32-P4-NANO-schematic.pdf), read 2026-12-22. Nothing tried on a board yet.

- **CPU**: ESP32-P4, two RISC-V cores at up to 360 MHz plus a low-power core; 768 KB L2 memory, 32 MB PSRAM in the package, 16 MB flash. Not Xtensa: every Ace ELF must be rebuilt.
- **Radio**: none in the P4. An ESP32-C6-MINI-1 on SDIO (GPIO 14-19, reset GPIO 54) gives Wi-Fi 6 and Bluetooth **LE only**: classic Bluetooth keyboards and mice can't work.
- **Display**: no video output, only MIPI-DSI, 2 lanes, on a 15-pin Raspberry Pi 4 style connector. The DSI bridge takes RGB888, RGB565, YUV422 or gray, no palette. The PPA has palette (CLUT) RAM in hardware, but IDF 6.1's driver doesn't support it (`ppa_blend.c:199`).
- **USB**: Type-C is a USB-UART bridge on UART0 (GPIO 37/38, also on the header), used for power and flashing. Type-A is the high-speed OTG port. GPIO 24/25, the chip's full-speed USB pins, are free on the header.
- **Audio**: ES8311 codec on I2S (GPIO 9-13), NS4150B speaker amplifier (enable GPIO 53), microphone. No headphone jack.
- **Storage**: microSD, 4-bit SDIO (GPIO 39-44).
- **Network**: 100 Mbit Ethernet (IP101).
- **Clock**: 32.768 kHz crystal (GPIO 0/1) and a header for a rechargeable RTC battery.
- **I2C**: GPIO 7 (SDA) and 8 (SCL), shared by the codec and the DSI and CSI connectors.
- **Free GPIOs**: the header has 28, but 11 already have a job: 0/1 (32 kHz crystal), 6 and 54 (C6), 7/8 (I2C), 24/25 (native USB), 37/38 (UART0), 53 (amplifier). Left: 17 (2, 3, 4, 5, 20, 21, 22, 23, 26, 27, 32, 33, 36, 45, 46, 47, 48); GPIO 36 is a strapping pin.
- **Parallel RGB (LCD peripheral)**: signals go to any GPIO through the matrix; the bus is 8, 16 or 24 bits wide, but unused data lines, PCLK and DE can stay unconnected (-1). With `no_fb`, the `on_bounce_empty` callback fills each bounce buffer, which is where an 8-bit framebuffer can go through a palette (CPU cost not measured).
- **Buttons**: BOOT (GPIO 35, shared with Ethernet TXD1), RESET.

## Open design questions

In interview order; each answer becomes an entry in `DECISIONS.md`.

1. Video output: VGA from the P4's pins, 12-bit color (DECISIONS). Open: Andre's shared discussion of 2026-12-22 is still to be read (claude.ai blocks automated reading; he pastes it).
2. Code base: start from Ace's code, or a new kernel that ports its programs.
3. Kernel design: what "better" means (process isolation, processes and `fork`, system call interface), and where the POSIX layer sits.
4. The USB link to the PC: which port, which protocol, what it exposes (screen, input, files, processes, logs, flashing).
5. Input: BLE only, or USB keyboard and mouse as well.
6. Graphics architecture: who draws, now that no separate card does; the palette policy.
7. Dumb terminal: which UART pins and voltage, USB serial adapters (FTDI), a program or a boot mode.
8. The rest of the board: headphones, RTC, I2C, wiring.

## Modules

None yet.

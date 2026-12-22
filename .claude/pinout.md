# Pinout

Every pin checked against Waveshare's schematic (2026-12-22); functions are the current design, not built yet. VGA resistors and connector: `modules/kernel/video.md`. Terminal, Qwiic and the monitor's DDC wiring: `design.md` "Connections".

Pins still without a use: GPIO 25 (free) and GPIO 6 (once the C6 is known to leave it alone).

## Header P1

| Pin | Net | Use | | Pin | Net | Use |
|---|---|---|---|---|---|---|
| 1 | 3V3 | | | 2 | 5V | |
| 3 | GPIO7 | I2C SDA (codec, Qwiic; monitor through the level shifter) | | 4 | 5V | |
| 5 | GPIO8 | I2C SCL (codec, Qwiic; monitor through the level shifter) | | 6 | GND | |
| 7 | GPIO23 | VGA G3 | | 8 | GPIO37 | UART0 TX (PC, Type-C), don't use |
| 9 | GND | | | 10 | GPIO38 | UART0 RX (PC, Type-C), don't use |
| 11 | GPIO5 | VGA HSYNC | | 12 | GPIO4 | VGA VSYNC |
| 13 | GPIO20 | VGA R3 | | 14 | GND | |
| 15 | GPIO21 | VGA R2 | | 16 | GPIO22 | VGA R1 |
| 17 | 3V3 | | | 18 | GPIO24 | Terminal mode switch, to GND (pin 20) |
| 19 | GPIO25 | free (USB pull-up at start) | | 20 | GND | |
| 21 | GPIO26 | VGA G2 | | 22 | GPIO27 | VGA G1 |
| 23 | GPIO32 | VGA B3 | | 24 | GPIO33 | VGA B2 |
| 25 | GND | | | 26 | GPIO36 | Terminal TX, through the level shifter; strapping pin, must be high for download mode |

## Header P2

| Pin | Net | Use | | Pin | Net | Use |
|---|---|---|---|---|---|---|
| 1 | 5V | | | 2 | LDO_VO4 | supply of GPIO 39-48 (VGA B1 and B0, Terminal RX) and the microSD; must be 3.3 V |
| 3 | GND | | | 4 | GND | |
| 5 | 3V3 | | | 6 | GPIO0 | clock crystal, don't use |
| 7 | GND | | | 8 | GPIO1 | clock crystal, don't use |
| 9 | GPIO3 | VGA R0 | | 10 | GND | |
| 11 | GPIO2 | VGA G0 | | 12 | GPIO6 | spare (also the C6's IO2; to check) |
| 13 | GPIO54 | C6 reset, don't use | | 14 | GPIO53 | speaker amplifier enable, don't use |
| 15 | GPIO47 | VGA B1 | | 16 | GPIO48 | VGA B0 |
| 17 | GPIO46 | Terminal RX, through the level shifter | | 18 | GND | |
| 19 | GPIO45 | microSD power, don't use | | 20 | C6 U0RXD | C6 firmware update |
| 21 | C6 IO12 | | | 22 | C6 U0TXD | C6 firmware update |
| 23 | C6 IO13 | | | 24 | C6 IO9 | C6 boot mode (firmware update) |
| 25 | GND | | | 26 | GND | |

## Used on the board, not on the header

| GPIO | Use |
|---|---|
| 9-13 | sound codec, I2S (DIN 9, LRCK 10, DOUT 11, BCK 12, MCLK 13; the codec's names) |
| 14-19 | C6, SDIO (its reset, 54, is on the header) |
| 28-31, 34, 35, 49-52 | Ethernet; 35 is also the BOOT button (opens the kernel monitor, except while Ethernet runs) |
| 39-44 | microSD (D0 39, D1 40, D2 41, D3 42, CLK 43, CMD 44) |

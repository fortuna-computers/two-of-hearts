# Pinout

Every pin checked against Waveshare's schematic (2026-12-22); functions are the current design, not built yet. The parts around the Nano and their pins are in "Parts and modules" below.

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

## Parts and modules

What the perfboard needs besides the Nano (DECISIONS "Small hardware picks", "Built on perfboard").

| Part | Qty | Connects to |
|---|:-:|---|
| Level shifter module, 4 channels, BSS138 type | 1 | monitor DDC and dumb terminal, "Level shifter" below |
| VGA connector, DE-15 female | 1 | "VGA connector" below |
| Resistors 470, 1k, 2.2k, 4.7k | 3 of each | the color lines, one of each per color, "VGA resistors" below |
| Resistors 47-100 ohm | 2 | HSYNC and VSYNC, "VGA resistors" below |
| Resistors 220 ohm | 2 | dumb terminal lines, between the connector and the level shifter |
| USB-C power connector on a small board, with 5.1k from CC1 and from CC2 to GND | 1 | "Power connector" below |
| Schottky diode, 3 A (1N5822 type) | 1 | between the power connector and 5V (Claude's pick, to confirm) |
| Male header, 6 pins | 1 | "Dumb terminal connector" below |
| Qwiic connector, JST-SH 4 pins | 1 | "Qwiic connector" below |
| Switch, on/off | 1 | GPIO 24 (P1-18) and GND (P1-20); no resistor |
| Power LED and its resistor (value to choose) | 1 | 3.3 V and GND; no GPIO |
| Female headers, 2x13, 2.54 mm | 2 | the Nano's P1 and P2, mounted upside down |
| Speaker from the Nano kit | 1 | the Nano's speaker connector |
| ML2032 cell and a CR2032-size holder | 1 | the Nano's battery connector; check the polarity printed on the board. Never a CR2032 or LIR2032 (`design.md` "Connections") |
| USB hub, external | 1 | the Nano's USB-A port |
| microSD card | 1 | the Nano's slot |

### Power connector

Power only, no data lines. The Nano's Type-C port may be plugged in at the same time.

| Pin | Goes to |
|---|---|
| VBUS | the diode's anode; its cathode (the end with the stripe) to 5V (P1-2) |
| GND | GND |
| CC1, CC2 | 5.1k each to GND, usually already on the small board. Without them a USB-C charger gives no power through a C-to-C cable |

- The diode keeps the PC's 5 V out of the charger. The other direction is covered by the Nano itself (Q2).
- It costs about 0.4 V, so the 5 V rail is about 4.6 V on this connector. Should be enough for the Nano, the hub, a keyboard and a mouse; to measure. If not: an ideal diode module instead, which loses almost nothing.

### Level shifter

The usual 4-channel board; the order of its pins varies, so go by the printed names. Which channel does what is Claude's proposal: all four are equal.

| LV side (3.3 V) | Goes to | | HV side (5 V) | Goes to |
|---|---|---|---|---|
| LV | 3V3 (P1-1) | | HV | 5V (P1-2) |
| GND | GND | | GND | GND |
| LV1 | GPIO 7, SDA (P1-3) | | HV1 | VGA pin 12 |
| LV2 | GPIO 8, SCL (P1-5) | | HV2 | VGA pin 15 |
| LV3 | GPIO 46, Terminal RX (P2-17) | | HV3 | 220 ohm, then terminal pin 4 |
| LV4 | GPIO 36, Terminal TX (P1-26) | | HV4 | 220 ohm, then terminal pin 5 |

LV and HV must not be swapped: the P4's pins take only 3.3 V.

### VGA connector

| Pin | Signal | Goes to |
|---|---|---|
| 1 | Red | the four red resistors, joined |
| 2 | Green | the four green resistors, joined |
| 3 | Blue | the four blue resistors, joined |
| 4, 11 | not used | nothing |
| 5, 6, 7, 8, 10 | GND | GND |
| 9 | 5 V for the monitor's EDID | 5V |
| 12 | DDC SDA | level shifter HV1 |
| 13 | HSYNC | GPIO 5 (P1-11), through its resistor |
| 14 | VSYNC | GPIO 4 (P1-12), through its resistor |
| 15 | DDC SCL | level shifter HV2 |

### VGA resistors

One resistor in series on each line, between the Nano's pin and the VGA connector. The four of a color join at the connector's pin. Bit 3 is the strongest, so it has the smallest resistor. The values are the ones Andre has (2026-12-22).

| Bit | Resistor | Red (VGA pin 1) | Green (VGA pin 2) | Blue (VGA pin 3) |
|:-:|---|---|---|---|
| 3 | 470 ohm | GPIO 20 (P1-13) | GPIO 23 (P1-7) | GPIO 32 (P1-23) |
| 2 | 1k | GPIO 21 (P1-15) | GPIO 26 (P1-21) | GPIO 33 (P1-24) |
| 1 | 2.2k | GPIO 22 (P1-16) | GPIO 27 (P1-22) | GPIO 47 (P2-15) |
| 0 | 4.7k | GPIO 3 (P2-9) | GPIO 2 (P2-11) | GPIO 48 (P2-16) |

| Sync line | Resistor | From | To |
|---|---|---|---|
| HSYNC | 47-100 ohm | GPIO 5 (P1-11) | VGA pin 13 |
| VSYNC | 47-100 ohm | GPIO 4 (P1-12) | VGA pin 14 |

### Dumb terminal connector

6-pin male header, FTDI cable (TTL-232R) order. An FTDI cable plugs straight in; its other end is the PC or machine we are the terminal of.

| Pin | Cable color | Cable signal | Goes to |
|---|---|---|---|
| 1 | black | GND | GND |
| 2 | brown | CTS (input) | pin 6, so a PC with flow control on doesn't wait forever |
| 3 | red | 5 V (output) | nothing: it would join two 5 V supplies |
| 4 | orange | TXD (output) | GPIO 46 (our RX) |
| 5 | yellow | RXD (input) | GPIO 36 (our TX) |
| 6 | green | RTS (output) | pin 2 |

- Pins 4 and 5 go through 220 ohm and the level shifter. Not 1k: with the shifter's two 10k pull-ups a low would reach about 0.7 V by calculation, close to the P4's 0.8 V limit.
- 5 V only: fine for 5 V and 3.3 V FTDI cables, whose chip takes 5 V. A bare 3.3 V device (another ESP32, a Raspberry Pi) must not be connected directly.

### Qwiic connector

On the I2C bus, 3.3 V only, straight to the Nano (not through the level shifter).

| Pin | Color | Signal | Goes to |
|---|---|---|---|
| 1 | black | GND | GND |
| 2 | red | 3.3 V | 3V3 |
| 3 | blue | SDA | GPIO 7 (P1-3) |
| 4 | yellow | SCL | GPIO 8 (P1-5) |

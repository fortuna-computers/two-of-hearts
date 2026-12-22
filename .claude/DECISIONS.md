# Decisions

Settled cross-cutting decisions (workflow, repository, build, hardware-wide), one entry each: what was chosen and why. A module's decisions are in its `.claude/modules/` file. Ace's decisions are in `../ace-of-clubs/.claude/` and don't bind this project.

- **2026-12-22, Workflow carried over from Ace of Clubs.** (Andre.) The working agreement, the tracks and their skills, the locks, the unattended queue, the documentation standard and the document layout are copied from Ace at 46da8070. Why: Andre wants to work exactly the same way.
- **2026-12-22, Base board.** (Andre.) The Waveshare ESP32-P4-Nano.
- **2026-12-22, Video: VGA straight from the P4's pins.** (Andre.) The P4's parallel RGB peripheral drives a VGA connector through resistor DACs, 800x600; no graphics card and no DSI-to-HDMI adapter. The P4 therefore draws and owns the screen itself. Not tried yet: a smoke test on the Nano comes before anything is built on it. Rejected: an LT8912B adapter on DSI (Claude's pick) and a Pico 2 card (one 480 KB screen fills its RAM).
- **2026-12-22, 12-bit color (4-4-4).** (Andre.) Four bits each of red, green and blue on the VGA resistor DACs: a 256-color palette out of 4,096. With the two sync lines it takes 14 of the free GPIOs. Why: leaves pins for the dumb terminal, and grays stay neutral. Rejected: 5-5-4 (one pin left), 3-3-2 (a palette would be pointless).
- **2026-12-22, New kernel, in layers.** (Andre.) A new kernel of Andre's own design, not a copy of Ace's. From the bottom: standardized drivers; "everything is a resource" (Andre's version of "everything is a file"); a thin POSIX layer; the applications. Ace's kernel is inspiration where useful. Its applications may be reused. Graphics and the window manager are completely new, because they draw on a framebuffer.
- **2026-12-22, Sound: the board's speaker first, stereo pins reserved.** (Andre.) The ES8311 and the mono speaker for now; three GPIOs stay reserved for an external stereo I2S DAC with headphones, as on Ace.
- **2026-12-22, USB link to the PC on the native port.** (Andre.) A USB connector wired to GPIO 24 (D-) and 25 (D+), the chip's USB Serial/JTAG, carries the PC link. Why: much faster than the Type-C port's serial bridge, gives JTAG, and costs none of the free pins.
- **2026-12-22, USB hub for wired devices.** (Andre.) A hub board connected inside the computer, as on Ace. How it connects is open (`design.md` "Connections").
- **2026-12-22, Dumb terminal over RX/TX.** (Andre.) An FTDI-type cable or any UART connects to two GPIOs, through a level converter for 5 V devices.
- **2026-12-22, Ethernet supported.** (Andre.) The Nano's own 100 Mbit port, next to Wi-Fi.

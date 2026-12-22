# Video

800x600 VGA straight from the P4's parallel RGB peripheral (DECISIONS "Video: VGA straight from the P4's pins", "12-bit color (4-4-4)"). Source: Andre's design notes of 2026-12-22, checked against the schematic, the datasheet and IDF 6.1. Nothing built or tested.

## Modes

Three modes, each with a 4:3 and a widescreen version (DECISIONS "Three video modes, for 4:3 and widescreen"):

| Mode | 4:3 | Widescreen | Color |
|---|---|---|---|
| GUI | 800x600 at 60 Hz (40 MHz pixel clock), one framebuffer | 960x540 if the monitor takes it, else 848x480 | 256-color palette |
| Game | 320x240, double buffered | 320x180, double buffered | own 256-color palette, also in a window |
| Text | as the GUI; no framebuffer | as the GUI; no framebuffer | 256 text and 256 background colors |

Text mode shows only text. Its font and other things can be configured, and the mouse selects and pastes.

## Wiring

Checked against the schematic: header positions and nets are right.

| Signal | GPIO | Header pin | Resistor |
|---|---|---|---|
| HSYNC | 5 | P1-11 | 47-100 ohm |
| VSYNC | 4 | P1-12 | 47-100 ohm |
| R3 / R2 / R1 / R0 | 20 / 21 / 22 / 3 | P1-13 / P1-15 / P1-16 / P2-9 | 510 / 1k / 2k / 4.3k |
| G3 / G2 / G1 / G0 | 23 / 26 / 27 / 2 | P1-7 / P1-21 / P1-22 / P2-11 | 510 / 1k / 2k / 4.3k |
| B3 / B2 / B1 / B0 | 32 / 33 / 47 / 48 | P1-23 / P1-24 / P2-15 / P2-16 | 510 / 1k / 2k / 4.3k |

VGA connector: R 1, G 2, B 3, HSYNC 13, VSYNC 14, GND 5, 6, 7, 8, 10. Full scale into 75 ohm at 3.3 V is 0.72 V by calculation (ignoring the pins' own resistance). B1 and B0 need LDO 4 at 3.3 V (`design.md`, VDD_IO_5).

## Palette

- A framebuffer byte is an index into 256 entries of 12-bit color, looked up for every pixel of every frame in the RGB driver's `no_fb` mode (`on_bounce_empty`, a hard deadline).
- Estimated cost: 5-7 cycles per pixel, 28.8 Mpixel/s, so 36-50% of one core at 400 MHz and 40-56% at 360. To be measured.
- The PPA has palette RAM in hardware, but IDF 6.1's driver doesn't support it (`ppa_blend.c:199`).
- System palette: 6x6x6 cube (levels 0, 3, 6, 9, C, F), 10 extra grays, 30 free entries. Programs ask for `color(r, g, b)`, not fixed indexes. Palettes change during vertical blanking; the OS restores the system palette when a game exits.

## Bring-up

1. RGB332, 8-bit bus, no palette, high bits repeated on the low pins (R0=R3, G0=G3, B1=B3, B0=B2).
2. 16-bit bus with 12 lines wired, and the palette lookup.
3. Measure: CPU per frame, framebuffer in SRAM against PSRAM, color lines at 0 V in blanking (scope).

## Open design questions

- **The signal that carries each game mode.** 320x180 is exactly a third of 960x540; 848x480 has no whole scale for it.
- **To test: 960x540 on Andre's monitor.** It is not a standard VGA mode.
- **To measure: the cost of switching palettes within a line** (DECISIONS "A windowed game keeps its own palette").
- **Text mode**: which font, the exact list of characters, what else is configurable. An 8x16 font gives 100x37 characters at 800x600, 120x33 at 960x540 and 106x30 at 848x480.
- **The most CPU time video may take.** Claude's pick: 60% of one core.
- **Where the framebuffer lives.** The notes put it in SRAM: 480 KB of the 768. The L2 cache takes at least 128 KB, so about 160 KB would be left for the kernel's data, stacks and DMA buffers, and Ace already ran out of internal RAM (its task 16.52). Claude's pick: PSRAM, with only line buffers in SRAM (about 29 MB/s of reads). Decide from the measurement.
- **The video core.** The notes give one core to video. Claude's reading: video has first call on that core, and other work may use the rest.

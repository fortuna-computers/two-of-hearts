# Decisions

Settled cross-cutting decisions (workflow, repository, build, hardware-wide), one entry each: what was chosen and why. A module's decisions are in its `.claude/modules/` file. Ace's decisions are in `../ace-of-clubs/.claude/` and don't bind this project.

- **2026-12-22, Workflow carried over from Ace of Clubs.** (Andre.) The working agreement, the tracks and their skills, the locks, the unattended queue, the documentation standard and the document layout are copied from Ace at 46da8070. Why: Andre wants to work exactly the same way.
- **2026-12-22, Base board.** (Andre.) The Waveshare ESP32-P4-Nano.
- **2026-12-22, Video: VGA straight from the P4's pins.** (Andre.) The P4's parallel RGB peripheral drives a VGA connector through resistor DACs, 800x600; no graphics card and no DSI-to-HDMI adapter. The P4 therefore draws and owns the screen itself. Not tried yet: a smoke test on the Nano comes before anything is built on it. Rejected: an LT8912B adapter on DSI (Claude's pick) and a Pico 2 card (one 480 KB screen fills its RAM).
- **2026-12-22, 12-bit color (4-4-4).** (Andre.) Four bits each of red, green and blue on the VGA resistor DACs: a 256-color palette out of 4,096. With the two sync lines it takes 14 of the 17 free GPIOs. Why: leaves two pins for the dumb terminal's RX/TX and one spare, and grays stay neutral. Rejected: 5-5-4 (one pin left), 3-3-2 (a palette would be pointless).

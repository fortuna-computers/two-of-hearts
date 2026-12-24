# The microSD card together with video (2.3b)

**Goal:** know whether the card and the video disturb each other, through the shared supply (LDO 4) or the PSRAM.

**Needs 2.3a done.** Its results are in `design.md` "Storage"; if it found something that breaks this plan (such as no 40 MHz), adapt or ask Andre.

## Decisions

`DECISIONS.md`, "How the microSD card is tested (2.3)". The 90% rule and the copy limit: `modules/kernel/video.md`, "Modes" and "Bring-up" (2.2d2).

## Steps

New firmware `bringup/sd-video`. Don't change the other test folders.

1. Copy `bringup/vga-wide-palette` without `load.c` and `load.h`, and `card.*` and `file_test.*` from `bringup/sd`. LDO 4 is acquired once, before `check_wiring()`.
2. **Order:** LDO 4, wiring check, video, signal check, card. The card is mounted from the main task, on core 0, so that its interrupt stays away from the video's core.
3. **The cases,** with noise in the framebuffer as now, the card at the fastest clock that 2.3a proved, and a video restart before each:

   | Case | Card | Buffer | Seconds |
   |---|---|---|---|
   | A | mounted, idle | - | 10 |
   | B | reading | internal RAM | 60 |
   | C | writing | internal RAM | 60 |
   | D | reading | PSRAM | 60 |
   | E | writing | PSRAM | 60 |

   - Within the measured time the 16 MB file is read or written over and over, and nothing is compared: comparing would add memory traffic of its own. The driver already reports a transfer with a wrong checksum. After each case, one pass outside the measured time compares the whole file.
   - The file is first written before case A. Print the card's speed in each case, next to the video's report.
4. **Power cycle under video:** with the "ramps" screen and the measurement on, unmount, `card_power_cycle()`, mount again and compare the file. Then run `check_signal()` again; it needs the framebuffer back at 0.
5. **The result:** `RESULT: ok` if all data is right, no case has a late buffer, a lost frame or a shifted picture (`lines_behind`), and step 4 passes. Buffers over 90% are printed, but don't fail it, so don't use the return value of `video_report()`.
6. **After `RESULT`,** for the eye: the "ramps" screen, with BOOT changing what the card does: idle, reading, writing, power off and on every 2 s. Print each change. Writing stops by itself after 2 minutes, to spare the card. Delete the file when leaving writing or reading, and write it again when needed: a board switched off here leaves at most one `twohtest.bin`, which the next run replaces.

## Tests

`make build`, `flash`, then `make log T=sd-video WAIT=500` (hold `TEST.lock` while a command runs; about 5 minutes).

Then ask Andre, looking at the blue and gray ramps on the Dell, for each BOOT step:
1. Do they flicker, or change brightness, when the card works, compared with idle?
2. Is there a flash or a jump when the card's power goes off or on?
3. If he has a multimeter: the voltage at LDO_VO4 (P2 pin 2, against GND on P2 pin 4), idle and writing. It should stay near 3.3 V.

## When done

- `.claude/design.md`, "Storage": the results. `modules/kernel/video.md`, "Bring-up": the video's numbers in the five cases.
- **If a case goes over 90%,** or data or picture fail: decide nothing. Give Andre the numbers, with the question in `OPEN_QUESTIONS.md`: does the OS limit the card's speed on widescreen, and to what?
- `STATUS.md`: 2.3 is finished; next in the bring-up is 2.4.
- No `doc/` pages. Move 2.3b to `TASKS_DONE.md` and delete this plan, in the same commit.

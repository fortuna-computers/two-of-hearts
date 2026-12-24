# Sound together with the video and the card (2.6b)

**Goal:** sound without gaps or noise while the 960x540 video runs and the microSD card is read, and a video that isn't disturbed. After 2.6a: it needs `bringup/sound` and the clock chosen there (`OPEN_QUESTIONS.md`, "Which clock and rate does sound use?").

## Decisions

`DECISIONS.md`, "How sound is tested (2.6)". The video's limits: `modules/kernel/video.md`.

## What to know

- The video sets the APLL to 74.25 MHz (`bringup/sd-video/main/video.c`, `set_apll()`), so sound must use the 160 MHz clock.
- The video's code runs on core 1. Sound and card stay on core 0.
- 6 buffers of 240 frames hold 30 ms of sound: the writing task may be late by about that much.
- A file block of 64 KB takes about 4 ms to read, so the sound task needs a higher priority than the reading.

## Steps

New firmware `bringup/sound-video`. Don't change the other test folders.

1. Copy from `bringup/sd-video`: `video`, `screens`, `wiring`, `card` and `file_test`; from `bringup/sound`: `sound`, `tones`, `main/idf_component.yml`. Files are copied, as in the earlier tests.
2. **`main.c`**: start as `sd-video` does (LDO 4, wiring check, video, signal check, card), then the sound at the chosen clock. A sound task on core 0, above the main task's priority, plays the tune in a loop and measures its longest wait between two writes.
3. Cases of 60 s, with noise in the framebuffer as in `sd-video`:

   | Case | Video | Card |
   |---|---|---|
   | A | off | idle |
   | B | on | idle |
   | C | on | reading 16 MB files, internal RAM |

   Case A runs before the video is started for the first time. Print the gaps, the longest wait, the real rate, the card's speed and `video_report()`.
4. In silence, 5 s with the amplifier on: the microphone's level (RMS) without video, with video, and with the card being read. Only reported: the room's noise is in it.
5. `RESULT: ok` if there was no gap, no late buffer, no lost frame, no shifted picture, every buffer within 90% of its time, and the file's data is right.
6. After RESULT, for Andre, BOOT goes to the next item, with the ramps on the screen: silence with the amplifier on, video only; the same while the card is read; the tune, video only; the tune while the card is read.

## Tests

`make build`, `flash`, then `make log T=sound-video WAIT=420` (hold `TEST.lock` while a command runs). Card in the slot, speaker connected, the Dell on the VGA.

1. `RESULT: ok`, twice.
2. Andre: any buzz or whine from the video or the card, compared with 2.6a? Does the picture stay steady?

If the sound has gaps, try 12 buffers before anything else, and report both. If the video goes over its time, repeat case B with the sound off, to see whose fault it is.

## When done

- `modules/kernel/video.md`, "Bring-up": the table of cases, as item 9. Remove its open question "Sound needs another clock than the APLL on widescreen".
- `.claude/design.md`, "Audio": noise heard or not, the buffers needed.
- No `doc/` pages. Move 2.6b to `TASKS_DONE.md` and delete this plan, in the same commit.

# Ethernet together with the video (2.8b)

After 2.8a.

**Goal:** know whether network traffic at full speed disturbs the 960x540 video, and what the video costs the network.

## Decisions

`DECISIONS.md`, "How Ethernet is tested (2.8)".

## What the board imposes

- Both use memory heavily: the palette's framebuffer is in PSRAM, and so may be lwIP's buffers and the test's table. The two cores share the L2 cache. The video's limit for copies of PSRAM is in `design.md` and `modules/kernel/video.md`.
- The video's core is 1 (`VIDEO_CORE`); everything of the network is on core 0 (2.8a).
- The pins don't collide, but BOOT (GPIO 35) can't be used while Ethernet runs: leave out the part of `sd-video` that waits for it.

## Steps

New firmware `bringup/eth-video`. Don't change the other test folders.

1. Copy `video.*`, `screens.*` and `wiring.*` from `bringup/sd-video`, and `net.*` and `server.*` from `bringup/eth`, with its `sdkconfig.defaults` and the `-O2` of `video.c`. LDO 4 at 3.3 V before the video, as there. No microSD.
2. `main.c`: wiring check, video, signal check, then Ethernet. A noise screen, as in `sd-video`, so that every pixel is looked up.
3. Each `RUN` of the server restarts the video first, then measures it (`video_begin_measure()`, `video_end_measure()`) from the first byte to the last. `DONE` also carries the verdict of the video, and the log has `video_report()`'s line. Add `RUN idle <seconds>`, with no data.
4. `pc.py`: make `bringup/eth/pc.py` accept the port and the list of runs, and use it for both, through `make eth T=eth-video` (`T` defaults to `eth` there). This is the one change allowed in `bringup/eth`.
5. The runs: idle 10 s, then send, receive and both, 20 s each: about 70 s, over 1,200 frames per case.
6. `RESULT: ok` if no byte is wrong, no connection is lost, and in every run `video_report()` is true (no lost frame, every buffer within 90% of its time) with no late buffer and `lines_behind` 0. The network's speed is only reported, next to that of 2.8a.

## Tests

Hold `TEST.lock` while a command runs. The Ethernet cable must be plugged into the Pi, with the `nano` profile of 2.8a.

1. `make build T=eth-video`, `make flash T=eth-video`, `make eth T=eth-video`: `RESULT: ok`, twice.
2. `make eth` with the 2.8a firmware still passes, since `pc.py` changed.
3. Andre looks at the picture during a `both` run: no jump, no flicker.

If the video is late: note which run, by how much and at which speed. Then try once with the test's data in a small internal buffer instead of the PSRAM table, to know whether the test or the network is the cause. Tune nothing else, and report.

## When done

- `.claude/modules/kernel/video.md`, "Bring-up", and `.claude/design.md`, "Network": the results, marked "measured".
- If the video is late, `OPEN_QUESTIONS.md`: what the OS must do about it (slower network, other buffers), with the numbers. Andre decides.
- No `doc/` pages. Move 2.8b to `TASKS_DONE.md` and delete this plan, in the same commit. Remind Andre to remove the `nano` profile if it is no longer needed.

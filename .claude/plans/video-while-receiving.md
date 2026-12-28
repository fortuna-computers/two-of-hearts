# The video's margin while the Wi-Fi receives (2.13)

Goal: find what takes the video's time while the Wi-Fi receives, and the settings with which the slowest buffer stays within 90% of its time (`modules/kernel/video.md`, "The framebuffer lives in PSRAM (2.2c2)"). Measurements only, with `bringup/radio-together`. No hands needed.

What is known: `design.md` "Radio", "Receiving takes the video's margin". Sending 80%, receiving 91-94% at 1.4 MB/s and 99.3% at 2.35. The slow buffers **started in time** (0.1-1.1 us late), so nothing held up the interrupt: the palette lookup itself was slower. That points to the memory: the picture and all the code are in PSRAM, behind one L2 cache. Ethernet does the same while receiving (89.8%; OPEN_QUESTIONS).

## Before measuring

1. `MODE=alone` for `radio-together`: skips `link_start()` and `keyboard_connect()`, so nobody has to press a key. `cases_start(false)` already copes with no keyboard. The C6's link must still start: see what `net_start()` needs of what `link_start()` did.
2. `make together-video` (`measure_video.py`, after `measure_share.py`): the card idle, 3 rounds of `receive` for 20 s, one `send` and one with no data. For each: MB/s, the worst buffer in %, how many were over 90%. The last line is one summary per run.
3. `bringup/wifi/network.txt` is not in git: in a queue's worktree, copy it from the main folder, and never print it.

## What to try

One change at a time against the base, each in its own build folder. In this order:

| | Change | It would mean |
|---|---|---|
| a | base, as it is now | |
| b | `CONFIG_LWIP_TCP_OOSEQ_MAX_PBUFS=4`, the old value | only the speed matters, if it is slower and better |
| c | threads with no core of their own go to core 0 | the C6's or lwIP's threads run on the video's core and fill its L1 cache |
| d | `CONFIG_CACHE_L2_CACHE_256KB=y`, twice the size | the L2 cache is too small for picture and network code; it costs 128 KB of internal RAM |
| e | `CONFIG_LWIP_IRAM_OPTIMIZATION=y`, and `CONFIG_LWIP_EXTRA_IRAM_OPTIMIZATION=y` | lwIP's code no longer comes from PSRAM |
| f | `CONFIG_LWIP_TCP_WND_DEFAULT=32768`, half | the PC sends smaller bursts |

- For c: `esp_hosted` has no option for it. Link with `-Wl,--wrap=xTaskCreatePinnedToCore` and turn `tskNO_AFFINITY` into 0, in a file only of this mode. Threads made with `xTaskCreateWithCaps` go another way: check with `vTaskList` or `uxTaskGetSystemState` that none is free any more.
- The generated `sdkconfig` keeps old values: check in each build that the change took. If d's option has another name or needs another one, look in the generated `sdkconfig`.
- The network changes from hour to hour, so measure the base again after every two changes, and compare percentages at similar speeds.
- Then the two best together, for 5 minutes of receiving.

## The end

- A set passes when 5 minutes of receiving have no buffer over 90%, no wrong byte, and at least 2 MB/s.
- If one passes, put it in `bringup/radio-together/sdkconfig.defaults` with its reason, and in `wifi/sdkconfig.defaults` when it is lwIP's, where 5.10b takes it from. Run `make wifi`: still `RESULT: ok`.
- If none passes, commit the measuring code and the numbers, and give Andre the options in the report: a slower Wi-Fi, larger line buffers in SRAM, or a limit above 90% while the network is busy. **He decides**; don't pick one.
- At most 45 minutes of measuring.

## Documents

`design.md` "Radio": a table of what was tried. OPEN_QUESTIONS: "How does the video keep its margin while the Wi-Fi receives?", and what it says about "Does receiving over Ethernet leave enough time for the video?". If c helps, "On which core the C6's threads run".

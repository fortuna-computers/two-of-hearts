# Status

Short on purpose: it is read at the start of every session. It says where the project is **now** and what comes next.
**Don't add an entry for each task done**: change the lines below that it makes untrue. What was done is in `tasks_done.yaml`, the commits and `doc/`; numbers and whys go in the module files, doubts and flaky tests in `OPEN_QUESTIONS.md`. The log of each task until 2026-12-31 is in git: `git show 28cb052d:.claude/STATUS.md`.

## Where we are (2027-01-01)
- **Stage:** hardware and kernel are designed. The next stage, the window manager, isn't started: Andre doesn't want to discuss it yet, and says when. What he has said is in `design.md` "Window manager"; the first question is overlapping windows, tiles, or one program at a time.
- **Bring-up (2):** done, but for the Bluetooth LE mouse (2.4.5) and the time without power (2.9.2), which need Andre.
- **PC link and test tools (3), kshell (4), emulator (6):** done. The PC tool takes screenshots (14.11, `doc/user/pc-link.md`), and the user tests compare pictures with `check_picture` (14.12, `doc/internals/pc-tool.md`).
- **Drivers on the Nano (5):** all work, also USB and Bluetooth keyboards, the monitor and Wi-Fi. Left: the Bluetooth mouse (5.8.6, waits for Andre's check) and Ethernet (5.10.6, with Andre).
- **Kernel modules (7):** files, resources, processes, settings, input, audio, network, Bluetooth, pty and the screen (`/dev/screen`, two pictures, screenshots) are built. `net` is done, over real Wi-Fi too (7.15). Left on the Nano: pairing by the OS (7.16.5, with Andre).
- **Programs:** they load with shared libraries (8.5), and `/rom/lib` has `res2h.1`, with the part of the C library that needs no files: strings, `strtol`, `qsort`, UTF-8, `setjmp`, `double` on the Nano, `exit`, and with `malloc` and an `errno` for each thread (8.2.1, 8.2.2; `doc/internals/c-library.md`), and `assert` (8.2.3.2), and `core.1`, with `stdio.h`, also `printf` and `scanf`, and `strtod` (8.2.3), and time, the locale and `fenv.h` (8.2.4), so it is whole. `math.1` has `math.h` for `float` and `double` (8.2.5), and `text.1` regular expressions, wide characters and `iconv`, with its Asian tables in `/rom/lib/iconv` (8.2.7). `res2h.1` also has our own `res2h`, whole (9.1.1, 9.1.2), and beside it `base2h.1`, with the program itself, folders and links (9.1.3), starting programs and reading signals (9.1.4), also by a function that runs at each (9.1.14), threads and locks (9.1.6), the keyboard and mouse (9.1.8), settings (9.1.5), sound (9.1.10), the network (9.1.11), Wi-Fi (9.1.12), Bluetooth (9.1.13), messages, shared memory, names and ptys (9.1.7), and the clock, restarting, random bytes and the log (9.1.9; `doc/developer/`). The kernel starts `/rom/bin/init` (11.9.1), which no image has yet.
- **Tests:** the full battery was all green at 7bcfed0, the board's too. 2.14, 3.11, 5.10.5, 7.33, 14.9.3, 11.9.1, 8.2.1.1, 8.2.1.2, 8.2.2, 7.15.10, 9.1.1, 9.1.2, 9.1.3, 10.2, 10.6, 10.3, 9.1.8, 9.1.5, 9.1.4, 10.4, 9.1.10, 9.1.11, 9.1.9, 9.1.7, 9.1.12, 9.1.14, 10.5, 7.32.1, 9.1.6, 7.32.2, 9.1.13, 10.7, 7.31, 9.1.15, 7.35, 14.12, 8.2.3.1, 8.2.3.2, 8.2.5, 8.2.4, 7.30.1, 11.3, 8.2.7, 8.3.1.1, 7.30.2, 8.3.1.2, 11.10.1, 7.30.3, 11.10.2, 8.3.1.3, 11.10.4 and 11.10.3 came after it, and ran only part of the board's tests. The board's list took 488 s, over the goal of 300, and 7.15.10 added 33 `c-formats` (8.2.3.2) 15, `c-math` (8.2.5) 2 to 6 `c-time` (8.2.4) 7, `c-text` (8.2.7) 7, and `terminal-core` and `terminal-speed` (7.30.1) 19, `user/terminal` (7.30.2, 7.30.3) 32, `user/shell` (11.10.1) 62, `posix-programs` (8.3.1.3) 13, `user/shell-database` and `user/shell-programs` (11.10.4) 21, `user/shell-files` (11.10.3) about 20; `posix` takes 27 of its 30 s.

## Next
- **The way to the shell** (order of Andre, 2026-12-31; all planned): 9.1 (`res2h` and `base2h`), done; then the terminal (7.30, `doc/user/terminal.md`), done, with the last 1,000 lines and the mouse. Of the C library (8.2), `core.1`, which the shell needs, is done too, and only `long double` (8.2.6, waits for an answer of Andre) is left; the shell (11.10) is begun: it runs programs, with pipes, files, wildcards and `&` (11.10.1, `doc/user/shell.md`), and one types with arrows, earlier lines and Tab (11.10.2), and has `dbget`, `dbset`, `dbremove`, `ps` and `kill` (11.10.4), and `ls`, `cp`, `mv`, `rm`, `mkdir`, `cat` and `write` (11.10.3); `edit` and `more` (11.10.5) are ready; init (11.9.2).
- **Screen:** 14.9.4, a bar that moves, for Andre to look at, is ready for `/dev`. The game mode is 14.3, 14.6 and 14.7.
- **Sound files:** `soundfiles.1` is in `/rom/lib`, with WAV (10.2), MP3 (10.3), MOD (10.4), XM (10.5), MIDI (10.6) and `audiofile`, which opens any of the first four (10.7), so it is whole. `play` (11.3, `doc/user/play.md`) plays them, with keys in a terminal; it is the first program of `programs/`, and the next ones only need a folder there and a line in the `Makefile` (`doc/internals/rom.md` "The programs").
- **Giving something open to a running program** (7.32): built, with `res_give` in the kernel and `res2h_give` and `b2h_network_take` in our libraries (`doc/developer/res2h.md`). The sockets of the POSIX library (8.3.3) need it.
- **The POSIX library** (8.3, `modules/kernel/posix.md`): begun: `posix.1` has descriptors, pipes and `getopt` (8.3.1.1), files and folders (8.3.1.2), and starting programs, with `vfork`, `waitpid` and `system` (8.3.1.3), compared with Linux when the tests run (`doc/internals/posix.md`). `stat` on a card is slow, 34 ms (OPEN_QUESTIONS). Next 8.3.1.4, signals. In order: what `sh` of Ace needs (8.3.1, planned; 9.1.15 and the links in `/` (7.35), which it needs, are done; then the port, 11.7, planned), the coreutils and vi (8.3.2), threads and sockets (8.3.3).
- **To design:** the compiler on the board: vcc works on the Nano (9.2), and `/design 9` starts from "For the design" in `reports/9.2.md`.

## Watch out
- On the Nano kshell sometimes opens by itself about 1 s after the start, and a user test that runs alone then hangs: `scripts/pc-link.py --nano kshell exit`, or a reset, frees it (OPEN_QUESTIONS).
- `user/programs` hangs now and then on the board: run it again (OPEN_QUESTIONS).
- `screen` fails in most runs of `make test-threads` (OPEN_QUESTIONS).
- Two suites of tests at once on the Raspberry Pi make tests fail that pass alone, also for lack of room in `/tmp`.
- `test/run.sh` starts all with SIGINT ignored: a test that needs Ctrl-C sets its handler.
- A Bluetooth or Wi-Fi of the Nano that falls silent may be out of internal memory (5.12). Connections that nobody reads no longer cause it, over Wi-Fi.
- The board may hold an older kernel: `make nano-flash` brings it up to date. Its C6 has the firmware of 2.12 (`tasks/2.12.md`).
- **Still missing: `make test` on the Raspberry Pi (AArch64)** since `vfork` (8.3.1.3, whose assembly for it was never even assembled) and the trial 8.7 (`posix-threads`), the new loader (8.5.1 to 8.5.3) and the C library, whose `setjmp` is other code there (8.2.1).

- In `library/base2h`, never ask for memory (`malloc`, `create_unnamed`) with `library_lock`, only with `memory_lock`: `waiting.h` says why (9.1.14).
- A new header in `library/c/adapted/`: build once with `CCACHE_RECACHE=1 make`, or `ccache` gives back the old objects.

## By hand, for Andre
On the board, with the OS:
- **A setting on the real card** (7.10.3), in kshell: `set /settings/system system/time_zone "-03:00"`, `date`, `restart`, `date`.
- **A secret** with the real NVRAM and card (7.10.2), in kshell: `set /settings/secrets password "x"`, `restart`, `cat /settings/secrets`, then `rm /settings/secrets`.
- **The terminal** (7.30.2), on the monitor and with a USB keyboard: `make nano-flash`, then `scripts/pc-link.py --nano run :/rom/bin/terminal /rom/bin/play /sd/song.mp3`. The line with the time must run, and the keys of `play` work; `q` ends both.
- **The mouse and the last lines of the terminal** (7.30.3), with a USB mouse and keyboard: `make nano-flash`, then `scripts/pc-link.py --nano run :/rom/bin/terminal /rom/bin/shell`, and run something with more text than fits. Is the pointer's speed good? The wheel and Shift+Page Up must go back, and a key must return.
- **The shell** (11.10.1, 11.10.2), on the monitor: `make nano-flash`, then `scripts/pc-link.py --nano run :/rom/bin/terminal /rom/bin/shell`. `help`, `play /sd/song.mp3`, Ctrl-C and `exit` must work, and while typing the arrows, Up and Down, and Tab (`pl`, Tab, `/sd/`, Tab twice).
- **`play`** (11.3): `make nano-flash`, a song on the card, then `scripts/pc-link.py --nano run :/rom/bin/play /sd/song.mp3`: it must sound clean to the end. A `.mid` too. The keys need the terminal: see above.
- **Turning off** (7.31): `make nano-flash`, then with the monitor on, `off` in kshell: it must show "You can turn off the power now." The reset button starts the board again.
- **The card** (5.6): take it out and put it in, watching `show sd`, `show fs`, the log, and the monitor for a blink of blue.
- **Sound from a program** (9.1.10): `make nano-flash`, then `scripts/pc-link.py --nano run build/nano/programs/try-sound.prog`: each part must sound as it says (an argument, 1 to 7, plays one).
- **Sound** (5.9): `scripts/pc-link.py --nano do sound tone` at volumes 30 and 100 (`set sound.volume 30`): no click or hiss before and after; then `do sound restart` while it sounds.
- **The volume** (7.14.5): `do audio note 19 60 5000`, and meanwhile `set /dev/audio/settings volume 30`: it must get quieter. After `restart` it is still 30, with the card in.
- **Voices** (7.14.4): `make test` and listen to `build/audio-demo.wav`; then on the board `do audio note 0 60 500` and `do audio drum 38`. Is a voice as loud as it should be beside samples (OPEN_QUESTIONS)?
- **The network in `base2h`** (9.1.11), over Wi-Fi: `make nano-flash`, `make nano-tests`, join a network, then `scripts/pc-link.py --nano run build/nano/programs/try-network.prog get example.com` must show the first lines of the page. With `serve 8080` in its place, a browser on the PC at the board's address and `:8080` must show the PC's own address.
- **Wi-Fi in `base2h`** (9.1.12): `make nano-flash`, `make nano-tests`, then `scripts/pc-link.py --nano run build/nano/programs/try-wifi.prog` must list the networks around for 10 s. With `join NAME` it asks for the password and must end with "all done" (a wrong one: "wrong password", after about 26 s); `forget NAME` removes it.
- **Bluetooth in `base2h`** (9.1.13), with the RK302: `make nano-flash`, `make nano-tests`, then `scripts/pc-link.py --nano run build/nano/programs/try-bluetooth.prog` must list what is near for 15 s, the keyboard among it when it is in pairing mode. With `pair ADDRESS` it tells each step, with the number if one is needed, and ends with "all done"; `paired` lists it, `forget ADDRESS` removes it.
- **The network's name** (7.15.10): in kshell `wifi join NAME`, with the card in. Does the router's list of devices show `two-of-hearts`? From the PC, does `ping two-of-hearts` work (also with the router's own ending, such as `.lan`)? If not, 7.29 can be reopened.
- **The access point** (7.15.10): once joined, switch it off and on, watching `show net`: the board must join again by itself, within about a minute. Then `wifi forget NAME`, if it shouldn't stay.
- **The I2C bus** (5.4.1): SCL to ground on the Qwiic connector, then `do i2c_bus restart`: the log must name the line. Without the wire, another restart brings the bus back.
- **BOOT** (4.2.9): with `make nano-kshell`, press and release it: kshell must open.
- **The cable** (3.7.1.2): pull it in the middle of `make nano-test`, which must end with a clear error.
- **Keyboard and mouse in `base2h`** (9.1.8), with the USB ones: `make nano-flash`, `make nano-tests`, then `scripts/pc-link.py --nano run build/nano/programs/try-input.prog`. Each key, movement, button and turn of the wheel must be said in words, right for the layout; Escape ends it with "all done".
- **The monitor:** nobody has looked at what programs draw and write in `/dev/screen` (14.17, 14.9.2, 14.9.3).

In the emulator:
- **The window** (6.3.2), `make run WINDOW=1`: how the capture of the mouse, resizing, the lights in the title and typing in kshell (Ctrl+Shift+F12) feel, and the sound on real speakers.
- **Kshell's colors** (4.4), Claude's picks: screenshots in `.claude/reports/4.4-*.png`; one that displeases is a line in `kshell/internal.h`.
- **The time from the internet** (7.15.8): `make run`, then `show net` in kshell (`clock_set`).

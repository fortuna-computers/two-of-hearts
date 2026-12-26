# The emulator's sound (6.6b)

**Goal:** the driver `sound` plays with the Nano's format and pace: on the PC's speakers with the window, silently without it, and also into a WAV file with `--sound-file FILE`.

**Decisions:** `modules/kernel/drivers.md` "The emulator's other devices (6.6)". `sound.h` doesn't change.

Read first: `doc/internals/drivers.md` "Writing a driver" and "sound.h"; `platform/pc/screen.c` for a driver with a thread and how `stop` waits for it.

## The driver: `platform/pc/sound.c`

In `pc.h`: `extern SoundDriver sound_driver;` (device `PC sound`) and

```c
/* file: where to write what is played, or NULL. Ends the program with a message if it can't. */
void sound_init(const char *file);
```

- 48,000 samples/s, 1 channel, pieces of 240, 6 held (the one playing counts).
- A thread, by our own clock (`time_now_us`), not the speaker's: so the pace is the same with and without one. The time line begins with the first piece after `set_playing(true)`; the end of piece n is at n x 5 ms from there, computed from the start so that errors don't add up.
- At the end of each piece: `sound_finished_event`, then the next one begins. When a piece begins, its samples times the volume (`sample * volume / 100`) go to the speaker and the file. A new volume counts from the next piece.
- No piece waiting: 240 samples of silence begin, with `sound_gap_event(240)`.
- **A late thread** (busy PC) does all the ends that are due. If that empties the queue and more time has already passed, the time line begins again from now, with no gap event: the module had no chance to deliver.
- `set_playing(false)`: each piece held gives its `sound_finished_event` before it returns; the speaker's queue is cleared. Repeating either call is OK and changes nothing.
- `play`: `ERROR_BAD_REQUEST` when not playing or with 6 held. `set_volume`: above 100 too. It starts at 100, also after a restart of the driver.
- One lock for everything, also held during the events: a module never holds a lock of its own during a call (`doc/internals/drivers.md` "driver_retry").
- `stop`: ends the thread; the pieces held are forgotten, without events (the device goes away).

## The speaker: `platform/pc/speaker.c`, and `speaker-none.c` without SDL3

Chosen as `window.c` and `window-none.c` are (`NOT_BUILT` in the `Makefile`).

```c
void speaker_init(void);   /* after window_open; a failure is one line in the log */
void speaker_start(void);
void speaker_play(const int16_t *samples, unsigned count);
void speaker_stop(void);   /* at once */
```

- `speaker_init` (called by `main.c` only with `--window`): `SDL_InitSubSystem(SDL_INIT_AUDIO)`, then `SDL_OpenAudioDeviceStream` (default device, S16, 1 channel, 48,000), without a callback. Without it the other three do nothing. Tried on 2026-12-25 with SDL 3.2.10 and its `dummy` driver: `SDL_PutAudioStreamData`, `SDL_GetAudioStreamQueued` and `SDL_ClearAudioStream` do what is needed.
- `speaker_start`: 30 ms of silence first, then resume. `speaker_stop`: pause and clear.
- The two clocks drift apart: in `speaker_play`, if nothing is queued, put 30 ms of silence before; if more than 100 ms are queued, drop this piece.
- **`window_close` calls `SDL_Quit` while the drivers still run** (`window.c`; `main.c` stops the kernel after it). Change it to `SDL_QuitSubSystem(SDL_INIT_VIDEO)`, and destroy the renderer and the window before. The audio ends with the program.
- After a kernel crash the driver's thread is frozen, so the sound ends when the queue does. The freeze may catch it inside SDL with a lock of its audio: `window_crashed` and what follows must not call SDL's audio.

## The file

- WAV, 16 bits, 1 channel, 48,000. It has what was played, with the volume and the gaps, and nothing for the time not playing. Created (or emptied) by `sound_init`; a failure ends with status 1 and the reason, as in `folder.c`.
- The sizes in the header are rewritten at `set_playing(false)`, at `stop`, and once a second while playing, so that after `kill -9` it is still a good file.
- A write that fails, or a file that reaches 2 GB: one error line, and no more writing.
- A driver restart goes on in the same file; an emulator restart begins it again.

## Steps

1. `sound.c`, `speaker.c`, `speaker-none.c`, `pc.h`, `drivers.c` (after the NVRAM, or the mouse if 6.6a isn't there yet), `window.c`.
2. `main.c`: `--sound-file FILE`, in the usage too. `Makefile`: `make run SOUND_FILE=<file>`.
3. Tests; `make test`, `make test-threads`, and `make SDL3= BUILD=build/pc-no-sdl test`.
4. Documents, same commit: `doc/internals/emulator.md` (first paragraph, options, a section "Sound"); `doc/internals/drivers.md` "Writing a driver" if the rule on locks and events isn't clear there; Code map.
5. Tell Andre what is left for the ear: nothing plays yet, so the first real try is with the sound module.

## Tests

`test/pc/sound.c`, with a module of its own and a WAV in a temporary folder. Times with wide margins: a busy PC may be late, never early.
- `describe`.
- 100 pieces, always kept full: 100 finished events, no gap, at least 495 ms. The file has the same samples, in order, and a right header.
- `play` before `set_playing`, and a 7th piece: `ERROR_BAD_REQUEST`.
- Stop with 6 held: 6 events in all before it returns, none after; start again works.
- One piece, then nothing for 50 ms: gap events of 240 samples, and silence in the file. A piece after it plays.
- Volume 50 halves, 0 is silence, 100 is exact also for -32768 and 32767; 101 is refused.
- `driver_restart` while playing: the device comes back, not playing, volume 100.

`test/pc/emulator.sh`: `--sound-file` in a folder that doesn't exist ends with status 1; in a good one, a valid empty WAV.
`test/pc/window.sh`: with `SDL_AUDIO_DRIVER=dummy`, starts and closes cleanly; with a driver name that doesn't exist, one log line and it goes on. All the window's tests get `SDL_AUDIO_DRIVER=dummy`, so that they never use the real speakers.

## Open

Nothing.

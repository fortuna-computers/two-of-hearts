# play

The program `play`: plays WAV, MP3, MOD, XM and `.mid` files from the shell (11.3). The libraries that read the files: `modules/kernel/audio.md`, and DECISIONS "The libraries for sound files come from Ace of Clubs".

## Code map

What it does: `doc/user/play.md`. How it is built: `doc/internals/rom.md` "The programs".

| File | |
|---|---|
| `programs/play/main.c` | The arguments, the files in order, the result |
| `programs/play/samples.c` | Playing what `audiofile` reads, and the time that is heard |
| `programs/play/notes.c` | Playing a `.mid` |
| `programs/play/terminal.c` | The terminal and its settings, the keys and "stop", the line with the time, the messages |
| `programs/play/text.c` | What needs no system: the lines, the keys, where a jump goes |
| `test/pc/play-text.c` | The tests of `text.c` |
| `test/kernel/play.c`, `test/programs/library-in-terminal.c` | What is heard and shown, with a speaker and a pty. Only in the emulator |
| `test/user/play.py` | Real files of each format, on both |

## Decisions

- **2026-12-30, `play` works as in Ace of Clubs.** (Andre.) `play song.mp3 other.mid` plays the files in order, with a line about each, the running time, and keys to pause, jump 5 s back or forward, go to the next file and quit. Whatever isn't said here is as in `../ace-of-clubs/doc/user/apps/shell/play.md`: the options, the keys, the lines, the exit status. Why: small, once the libraries exist. The cost: a jump in a `.mid` must find the instruments and the tempo of the new place. Rejected: no keys and no time, only Ctrl-C; a full-screen player with a playlist, which a GUI player would do better.
- **2026-12-30, Nothing is added to Ace's `play`.** (Andre.) Why: it will be used mostly for testing. Rejected: volume keys (Claude's pick), repeat, shuffle, folders as arguments.
- **2026-12-30, The small choices of `play`.** (Claude's picks, Andre agreed.)
  - It plays WAV, MP3, MOD, XM and `.mid`, recognized by the first bytes, not by the name.
  - The line of a `.mid`: `song.mid: MIDI, 3 tracks, 2:31`.
  - Pause in a `.mid`: silence at once. The notes that sounded don't come back; the next ones play normally.
  - A jump in a `.mid`: silence, then the instruments, volumes and the like of the new place, but not the notes before it. The library finds them (`midifile`, 10.6).
  - A file that can't be played: a message that names it, then the next file; the exit status is 1 at the end.
  - All the streams of `/dev/audio` are taken: a message, and `play` stops at once. Why: the next file would fail too.
  - Without a speaker it goes on at the normal pace, in silence, as the kernel does. Ace's error "no audio" goes away.
  - Quitting: up to 0.2 s that the kernel already holds is still heard; a `.mid` lets its notes fade.
  - Input that isn't a terminal: no keys. Output that isn't one: no running time. Why: it works from a script.
- **2027-01-01, `play`, from planning (11.3).** (Claude's picks, Andre agreed.)
  - It uses `printf`, so it waits for `core.1` (8.2.3).
  - It is in `/rom/bin/play`, from `programs/play/`.
  - The running time needs the input to be a terminal too. Why: the shell gives a program in the background (`play x.mp3 &`) an input that isn't one, and the time would be written over the prompt.
  - Before the next file, also after `n`, it waits until what the kernel holds has played, up to 0.2 s. Why: otherwise the end of one song is mixed with the start of the next, and many `n` in a row, or many very short files, would take all 8 streams.
  - Ctrl-C and `kill` arrive as "stop": it puts the terminal back as it was and ends with 0, as with `q`.
  - The arrows that already wait are one jump. Why: a jump in an XM or MOD goes through the song again up to the place.
  - A `.mid` that is over 0.5 s late, such as after another program paused `play`, goes on from where it was. Why: otherwise all the late notes would sound at once.
  - Errors have the system's text. Only "all the streams are taken" has its own: `play: too many sounds are playing`.
  - Andre's listening on the board is in STATUS "By hand", and doesn't hold the task.
- **2027-01-01, `play`, from its development (11.3).** (Claude's.)
  - `audiofile` is tried first, and `midifile` only after "not a sound format". Why: `midifile_open` loads the whole file before it looks at it, and refuses one over 4 MB, as most songs are. The plan had the opposite order.
  - The first write, and each one after the sound ran dry, has 100 ms, the others 20. Why: the speaker's driver takes the first 20 ms at once, and there was a hole of 5 ms at each start.
  - A file over 4 MB that no reader knows is "this sound format isn't supported", not "too big". Why: no `.mid` is that large.
  - A terminal whose settings can't be changed gives no keys, and the files play all the same.
  - Measured on the Nano: `reports/11.3.md`.

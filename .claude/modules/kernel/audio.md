# audio

The module `audio` (task 7.14; design finished 2026-12-28, Andre), above the driver `sound` (`design.md` "Sound"; `drivers.md`): it plays what programs write, all at once. Decided before: DECISIONS "The kernel mixes sound", "Sound: samples, a synthesizer and the beep", "The synthesizer and the beep are in the kernel module", "The volume stays in the sound driver", "A module reads and saves its own settings".

```
/dev/audio/midi        notes, as MIDI messages; the beep too
/dev/audio/data        samples, as a WAV stream
/dev/audio/settings    volume and mute, the speaker's rate and channels (read-only), and what is playing
```

```
player:  44,100 stereo -> buffer -> convert --+
game:    22,050 mono   -> buffer -> convert --+-> add up -> limit -> driver `sound` (48,000 mono)
game:    MIDI notes    -> synthesizer --------+
```

- **Each open is a stream of its own**, with its header and buffer in `data`, and its 16 channels and own instruments in `midi`. One program can open several, such as music and an explosion.
- **Every 5 ms** (a piece of the driver) the mixer takes a little from each stream, converts it, adds everything up and hands the result to the driver.
- **An instrument** is two waves, each with its ADSR, and how one bends the other: the numbers of an AdLib instrument, about 11 bytes. Many are double: two such sounds for one note. Noise is a wave of an instrument, such as a snare or an explosion.
- **MP3** is decoded outside the kernel, by a program or library that writes WAV to `data`.

## Code map

How it works: `doc/internals/audio.md`.

| File | What it has |
|---|---|
| `kernel/instrument.h` | `Instrument`, and the message that hands one over: for the kernel and programs |
| `library/base2h/sound.h`, `sound.c`, `notes.c`, `instruments.h` | Sound for programs, in `base2h.1`: samples, notes, the volume, the beep |
| `kernel/audio/audio.h`, `audio.c` | `/dev/audio`, the thread, the driver's calls and events, the part |
| `kernel/audio/samples.h`, `samples.c` | The streams of `data`: ring, conversion, their places |
| `kernel/audio/notes.h`, `notes.c` | The streams of `midi`: queue, places, the synthesizer; the notes of `do audio note` and `drum` |
| `kernel/audio/settings.c` | The volume and mute, and the database `/dev/audio/settings`; its header is `audio.h` |
| `kernel/audio/wav.h`, `wav.c` | The header of a WAV, byte by byte |
| `kernel/audio/mixer.h`, `mixer.c` | The sum to a piece for the speaker, turned down if too loud |
| `kernel/audio/synth.h`, `synth.c` | The synthesizer: `Instrument`, voices, envelopes, and `run_waves`, where the time goes |
| `kernel/audio/synth-tables.h`, `synth-tables.c` | The quarter of a sine and the powers of two |
| `kernel/audio/midi.h`, `midi.c` | A stream of MIDI messages to notes: channels, pedal, a program's own instruments |
| `kernel/audio/instruments.h`, `instruments.c` | MIDI's instruments and drums. Made by `scripts/instruments.py` from `third_party/freedoom-genmidi` |
| `kernel/audio/our-instruments.c` | The beep (bank 1) and the cabasa |
| `test/kernel/audio-sound.h` | How a test measures samples |
| `test/kernel/audio-driver.h` | A speaker whose pieces end when the test says |
| `test/kernel/audio-samples.c`, `audio-wav.c`, `audio-mixer.c` | `data`, from the write to the speaker; the header; the mixer |
| `test/kernel/audio-notes.c` | `midi` and the actions, from the write to the speaker. Only in the emulator |
| `test/kernel/audio-programs.c`, `test/programs/use-sound.c` | The beep's bytes and an own instrument, from a program. Only in the emulator |
| `test/kernel/library-sound.c`, `test/programs/library-sound.c`, `try-sound.c` | The functions of `base2h`, and their try-out |
| `test/kernel/audio-settings.c` | `settings`, to the driver and the card |
| `test/pc/audio.c` | The whole kernel, into the sound file, and `build/audio-demo.wav` for the ear |
| `test/kernel/audio-midi.c` | Each message, and every instrument. Only in the emulator |
| `test/kernel/audio-synth.c` | The sound, measured. Only in the emulator |
| `test/kernel/audio-same.c` | The board gives the same samples: a checksum |
| `test/nano/audio-speed.c` | The time of a piece: all the voices, 4 streams, and both; no gap while the card is read |

`soundfiles.1`, the programs' library for sound files: `doc/developer/soundfiles.md`.

| File | What it has |
|---|---|
| `library/soundfiles/source.h`, `source.c` | A file or a block of memory, for all the readers. Hidden |
| `library/soundfiles/audiofile.h`, `audiofile.c` | Any of the four formats of samples through one interface |
| `library/soundfiles/wavfile.h`, `wavfile.c` | The WAV reader |
| `library/soundfiles/midifile.h`, `midifile.c` | The reader of `.mid` files: tracks, time, the jump |
| `library/soundfiles/mp3.h`, `mp3.c`, `third_party/minimp3/` | The MP3 reader, and its decoder |
| `library/soundfiles/mod.h`, `mod.c`, `mod-sniff.h`, `third_party/micromod/` | The MOD reader, and its player |
| `library/soundfiles/xmfile.h`, `xmfile.c`, `xm-sniff.h` | The XM reader |
| `library/soundfiles/xm-repair.h`, `xm-repair.c` | Repairs or refuses a damaged XM, before libxm sees it |
| `library/soundfiles/libxm-xm.c`, `libxm-load.c`, `libxm-play.c`, `libxm-more.h`, `xm-config.h`, `xm-compat/`, `third_party/libxm/` | Its player, with our options, the functions and headers that it lacks, and what we add |
| `test/kernel/soundfiles.c`, `test/programs/soundfiles-wav.c`, `soundfiles-midi.c`, `soundfiles-source.c`, `soundfiles.h` | Its tests, by programs. Only in the emulator |
| `test/programs/soundfiles-mp3.c`, `soundfiles-mp3-source.c`, `soundfiles-need.h` | The MP3 reader's tests |
| `test/programs/soundfiles-mod.c` | The MOD reader's tests |
| `test/programs/soundfiles-any.c`, `try-soundfiles.c` | The tests of `audiofile`, and the try-out of the library |
| `test/programs/soundfiles-xm.c`, `soundfiles-xm-math.c`, `soundfiles-xm-math.py` | The XM reader's tests, and those of its three functions |
| `test/sound-files/` | Real files for them, in `/rom/sounds` of the tests' image, with where each comes from |
| `test/nano/soundfiles-speed.c`, `test/programs/soundfiles-speed.c` | The time of the decoders on the board |

## Decisions

- **2026-12-28, Instruments are FM sounds (7.14).** (Andre.) In a synthesizer note one wave bends another, and each has its own ADSR, as in the AdLib cards and the keyboards of the 80s; the simple waves and noise stay too. Why: ADSR shapes only the loudness, so a simple wave with a piano's ADSR still sounds like a toy; an FM instrument is a small table of numbers and takes almost no memory. The cost: more arithmetic for each note, to be measured. Rejected: only simple waves with ADSR, as in Ace; recordings of real instruments, the closest to real, but they have to be found, stored and kept in memory, and much of it would be lost on the small speaker.

- **2026-12-28, Programs can bring their own instruments (7.14).** (Andre.) The system has a list of ready ones, chosen by name, such as `piano` and `flute`; a program can also hand over its own table of numbers and play it. Why: games need their own effects, and an instrument editor becomes possible. The cost: the fields of the table are part of the interface, so changing them later breaks programs. Rejected: only the ready ones.

- **2026-12-28, The program keeps the time of a melody (7.14).** (Andre.) Each message in `/dev/audio/midi` takes effect as it arrives; the program sleeps between notes, and a game plays its music from a thread of its own. Why: the kernel stays simple, and a library can hide the thread. The cost: a program that is late plays the note late. Rejected: messages that say when they apply (a queue of future notes in the kernel, with a limit and a way to cancel).

- **2026-12-28, Notes are MIDI, in `/dev/audio/midi` (7.14).** (Andre.) A program writes the binary messages of the MIDI standard to a stream: `90 3C 50` starts middle C on channel 1 at loudness 80. Why: the protocol exists and is documented (Andre's point); a player of `.mid` files mostly sends on the events of the file at the right time, a USB MIDI keyboard could be added later, and there is a standard list of 128 instruments, plus drums. The cost: no notes typed with `echo` (a small command can play them), and no length in a note (an instrument that fades by itself needs none, such as a beep). MIDI has no standard way to describe an FM instrument, so a program's own ones need a format of ours. Rejected: our own text messages, with an optional length.

- **2026-12-28, What is in `/dev/audio` (7.14).** (Andre.) `midi` plays the instruments, and can be used for the beep; `data` plays samples; `settings` has the information and the volume. Noise has no path of its own: it is one of the waves of an instrument, such as a snare or an explosion.

- **2026-12-28, Samples are a WAV stream, in `/dev/audio/data` (7.14).** (Andre.) A program writes a WAV header, which says the rate, bits and channels, then the samples; the kernel converts them to what the speaker plays. Each open is a stream with its own header, so programs with different formats play at once. A player of MP3 decodes outside the kernel and writes the result as WAV; when it doesn't know the length, the header has the largest number, which means "until the stream closes". A write waits while the stream's buffer is full, so the player needs no clock. Why: the format exists, and `cat song.wav > /dev/audio/data` plays a file. The cost: the kernel reads the header and converts each stream. Rejected: only the speaker's format, with the conversion in each program or a library, as in Linux's ALSA; Linux's `ioctl` to choose the format doesn't exist here.

- **2026-12-28, Instruments are AdLib's, plus a noise wave (7.14).** (Andre.) An instrument has the numbers of the AdLib chip's, about 11 bytes: two waves, each with its ADSR, and how one bends the other; we add noise as a wave. The synthesizer is ours and understands those numbers, without being an exact copy of the chip. Why: complete sets of MIDI's 128 instruments and drums exist for it, while making them by ear takes long; a program's own instruments get a known format; and it has the sound of DOS games. The cost: ADSR in AdLib's 16 steps, not in milliseconds, and only two waves for each instrument. The set must have a license that lets us copy it (Doom's doesn't). Rejected: an FM of our own, with milliseconds and more waves, but every instrument made by hand.

- **2026-12-28, A program's own instruments go inside its MIDI stream (7.14).** (Andre.) In a "system exclusive" message, which MIDI reserves for each maker's data, ours says that from now on an instrument, such as 5, is these numbers (their format: "Instruments are AdLib's, plus a noise wave"). It counts only for that open stream and is forgotten when it closes. Why: other programs keep the normal instrument, nothing has to be cleaned up, and a `.mid` file can carry its own instruments. The cost: it is binary, so a small library function builds it. Rejected: a path of its own, `/dev/audio/instruments`, which the kernel would have to connect to the notes of each program.

- **2026-12-28, The small choices of `audio` (7.14).** (Claude's picks, Andre agreed.)
  - Each open of `midi` has its own 16 channels. Why: programs never change each other's instruments.
  - When too many notes sound, a new one takes the place of the oldest that is already fading, or else of the oldest.
  - MIDI messages we don't support are ignored. Why: the standard expects it.
  - The beep is a ready-made instrument that fades by itself; a library function, `beep()`, plays it through `midi`.
  - WAV with 8 or 16 bits, mono or stereo, 8,000 to 48,000 samples/s. Any other is a clear error for the program.
  - Each stream of samples holds about 200 ms. One that runs dry is silent until more samples come.
  - When too many streams are open, opening another is a clear error.
  - When a program closes a stream, ends or crashes, its notes that fade by themselves (beep, piano) play to their end, those that would sound forever (flute) are let go, and the samples already written play to the end. Why: a program can beep and end at once.
  - When the sum is too loud, the mixer turns it down for a moment, as Ace's does.
  - If the driver `sound` fails, programs go on at the same pace, in silence, until it is back.
  - The largest numbers of notes and streams are set after measuring on the board; the aim is at least 16 notes and 4 streams of samples.
  - `settings` has `volume`, which is saved, `mute`, and, read-only, the rate and channels of the speaker, how many streams are open and how many notes sound.

- **2026-12-28, The instruments are Freedoom's (7.14).** The set of the free version of Doom, BSD license, with a credit: DMXOPL's instruments, given to Freedoom by their author. Why: complete but for one drum, improved over years, only AdLib's first four waves, and Freedoom took out the five that matched Doom's own data. That is why it isn't DMXOPL itself, though its license is MIT.

- **2026-12-28, Double instruments play both halves (7.14).** (Andre.) In that set 97 of the 128 instruments and 21 of the drums are two AdLib instruments that play the same note, slightly out of tune. We play both, and a program's own can be double too. Why: they sound as their author made them. The cost: such a note is as much work as two. Changes "only two waves for each instrument". Rejected: only the first half, for twice as many notes.

- **2026-12-28, The bytes of an instrument (7.14).** (Andre.) `F0 7D "2H" KIND NUMBER`, 27 bytes as 54 half bytes, `F7`: `7D` is the maker number that MIDI leaves free for non-commercial use, and KIND says instrument or drum. The 27: the kind (double, fixed note), that note, how far out of tune the second half is, and 12 for each half, in the order of `.sbi` files. Noise is wave 8. Why: an instrument from an AdLib editor goes in as it is, and half bytes are easy to read in a dump. `2H` was added so that an old file that uses `7D` can't be taken for ours. Existing `.mid` files play as always, and other players skip ours. Rejected: 7 bytes packed in 8 (36 bytes in place of 54).

- **2026-12-28, The plan of `audio` (7.14).** (Claude's picks, Andre agreed.) Exact behavior: the plans `audio-*.md`, then `doc/internals/audio.md`.
  - MIDI: notes, instruments, bends, volume, pedal, "all off"; drums on channel 10. Left and right are ignored: one speaker.
  - Too many notes: the second halves of old double notes go first, then as decided above. Why: the music gets thinner before a note disappears.
  - Our own ready-made instruments are in MIDI's bank 1; the beep is number 0. Why: the 128 are all taken. The cabasa, missing in the set, is ours, from noise.
  - The instruments are a table inside the kernel, about 5 KB, made by a script. Rejected: a file in `/rom`.
  - A WAV that we don't play: an error of the write that completes the header. What comes after the samples is ignored.
  - The volume is 70 at first; mute isn't saved.
  - After 2 s of silence the amplifier goes off.
  - Audio may take at most a quarter of one core with everything playing. If 32 voices (16 double notes) and 4 streams don't fit, Andre decides.
  - Kshell: `do audio note`, `do audio drum`, to try instruments by ear.
  - Only the audio thread touches the synthesizer: MIDI bytes wait in a queue until the next piece, 5 ms at most. Why: no lock, and a write never waits for the arithmetic.

- **2026-12-29, How the synthesizer makes a sample (7.14.1).** (Claude's.)
  - A wave is read from a whole period in memory (16 KB for the eight, made at the start) and multiplied by its loudness. Levels, envelope and tremolo are still added as logarithms, but once in 8 samples. Why: adding the logarithm of the wave too, for each sample, as the plan said, took 1,567 µs for 5 ms of 32 voices.
  - A voice that is taken goes to 0 in a straight line from its last sample, in 1 ms, and doesn't itself play on. Why: no click, and no work.
  - A second half can take the place of a whole note, when no double note is left to make thinner.
  - Measured on the Nano (5 ms of sound, 32 voices, everything on, the drivers running): 885 µs with AdLib's waves, under 1,000 with all the waves mixed, and 1,117 (the slowest 1,210) if all is noise. With the mixer's 250, only that last one would be over the quarter of a core.

- **2026-12-29, The instruments and the messages (7.14.2).** (Claude's.) Behavior: `doc/internals/audio.md`.
  - `scripts/instruments.py` raises all by an octave. Why: Doom's player, for which they were made, plays note 57 at 440 Hz; measured, all are then where MIDI wants them.
  - Freedoom's set uses all of AdLib's eight waves, not only the first four as "The instruments are Freedoom's" says; the synthesizer has them all.
  - "Our" is what the system has in bank 1, "own" what a program hands over. Why: one name, one thing; so `our-instruments.c`.
  - A key that is struck again under the pedal ends its note that only the pedal held. Why: as on a piano, and the synthesizer couldn't tell the two apart later.
  - `Bn 123` under the pedal leaves the notes to it, as the standard says.
  - `Bn 98`, `Bn 99` and `Bn 121` end the choice of a parameter. Why: files that set the makers' parameters would change how far a bend goes.
  - The reset also forgets the program's own instruments: everything as at first.

- **2026-12-29, The samples and the mixer (7.14.3).** (Claude's.) Behavior: `doc/internals/audio.md`.
  - The gain goes down in a line that ends just before the first sample that is too loud. Why: nothing is cut, and there is no click.
  - A stream whose samples have all come, by its header, plays without waiting for the close. Why: a short sound would wait for the 20 ms that it doesn't have.
  - A driver that refuses something is tried again after 1 s. Only the first speaker is used.
  - Without a driver, at most 1 s that was missed is caught up. Why: after a long pause the thread would swallow all at once.
  - The header's bytes per second and per frame aren't looked at. Why: they follow from the rest, and some programs write them wrong.
  - Measured on the Nano (5 ms of sound, 4 streams at 44,100 stereo, the drivers running): 245 µs, the slowest 382. It was 508 without `-O2` and with the position looked at in each sample.

- **2026-12-30, The streams of notes (7.14.4).** (Claude's.) Behavior: `doc/internals/audio.md`.
  - A stream that closes gives its fading notes to nobody (`synth_leave`). Why: a new stream gets the same place, and its messages would reach them.
  - Those with a release of 0 are stopped then. Why: nobody could end them any more, and the speaker would stay on.
  - Messages without a note don't turn the speaker on. Why: closing a stream, or choosing an instrument, would switch the amplifier on for 2 s.
  - A write always wakes the thread. Why: waking it only when the queue was empty lost bytes that came while it was taking others, and the note never played.
  - The notes of `do audio note` have a channel each, and their time is counted in samples. Why: they don't change each other, and a late piece doesn't make them shorter. A drum is let go after 200 ms, since some hold.
  - Another rate than before, from another speaker, ends the notes that sound. Why: both platforms have 48,000, so nothing more was built.
  - Measured on the Nano (5 ms of sound, the drivers running, 4 streams at 44,100 stereo): with 16 double notes of MIDI 1,205 µs, the slowest 1,379; with AdLib's waves and everything on 1,220. No margin for more voices or streams.

- **2026-12-30, Sound for programs (10.1).** (Claude's picks, Andre agreed.)
  - `beep()` has no parameters and is always the same beep. Another note is a few bytes of MIDI.
  - It never waits, and returns an error that most programs can ignore, such as when no stream is free.
  - `instrument_to_midi` only fills in the bytes; the program writes them. Why: they can go into a `.mid` file too.
  - The instrument's format and that function are in `kernel/instrument.h`, for the kernel and programs. Why: one definition, and the kernel has no code that only programs use.
  - The library's file is `beep.h`, not `sound.h`. Why: `sound` is the driver. Since 9.1.10 the file is `base2h/sound.h`: one header for each group, and `beep()` is `b2h_sound_beep()`.

- **2026-12-30, Programs use the libraries for sound files as in Ace (10.2 to 10.5, 10.7).** (Andre.) Each format has its reader, with the same functions: open a file or a block of memory, read samples, jump, tell the position, close. `audiofile` is above them and finds the format by the first bytes; it is what most programs use. The functions: `../ace-of-clubs/doc/developer/audiofile.md`, `wav.md`, `mp3.md`, `mod.md`, `xm.md`.

- **2026-12-30, The libraries for sound files return an `Error` (10.2 to 10.5, 10.7).** (Andre.) As the system's calls and `beep()` do: `error = af_open("/sd/a.mp3", &file, &info)`. They read files with the system's streams, not with POSIX. Why: `library/` has one style, and they don't wait for the POSIX library (8.3). The cost: our wrappers of Ace and their tests change, and programs from Ace need small edits; the decoders stay as they are. Rejected: Ace's `NULL` and `errno`.

- **2026-12-30, The library for `.mid` files only reads (10.6).** (Andre.) It gives the next message and when it is due, in ms from the start, the length, and a jump. The program waits and writes the messages to `/dev/audio/midi`. Why: it works as the other readers, and its tests need no waiting; it follows from "The program keeps the time of a melody". The cost: each program that plays a `.mid` has a small loop. Rejected: a library that also plays, with a thread of its own; one can be built above this later, if games want it.

- **2026-12-30, The small choices of the libraries for sound files (10.2 to 10.7).** (Claude's picks, Andre agreed.)
  - Ace's names, such as `af_open` and `mp3_open`, but `wavfile.h` and `wavfile_open` for WAV. Why: the kernel has a `wav.h` (one name, one thing). The new library is `midifile.h`.
  - minimp3, micromod and libxm in the same versions as in Ace, unchanged, in `third_party/`, with their licenses.
  - A file that isn't sound, or of a kind that we don't read: `ERROR_SOUND_FORMAT`.
  - One MOD open at a time in each program; a second one is `ERROR_IN_USE`. Why: micromod keeps its state in global variables.
  - A `.mid` is loaded whole, up to 4 MB, as a MOD.
  - Of the kinds of `.mid`, 0 (one track) and 1 (several, played together). Kind 2 (separate songs) and time counted in film frames are `ERROR_SOUND_FORMAT`. Why: rare.
  - A track of a `.mid` that is cut short or wrong ends there, and the others play on.
  - After a jump in a `.mid`, the library first gives the instruments, volumes and the like of the new place, due at once. The program only silences the old notes.
  - Ace's tests of each reader come along, in the emulator. The board only measures the time that MP3, MOD and XM take: not known on the P4. On Ace's board, 8 busy channels of XM took 29% of the time.

- **2026-12-31, One library, `soundfiles.1`, for all the sound files (10.2 to 10.7).** (Andre, Claude's pick.) WAV, MP3, MOD, XM, `.mid` and `audiofile`, each with its own header. Why: since 8.5 a library is loaded whole, and `audiofile`, which most programs use, needs the four formats anyway; one file to load and one version number. Compiled from Ace's code for the P4: WAV 2 KB, MP3 22, MOD 8, XM 30, `audiofile` 2. The cost: a game that only plays MOD loads about 68 KB in place of 8. Rejected: a library for each format, and `audiofile.1` that names them.

- **2026-12-31, The interface of the libraries for sound files (10.2 to 10.7).** (Claude's proposal, Andre agreed.) The same six for `af_`, `wavfile_`, `mp3_`, `mod_` and `xmf_`:

  ```c
  Error    af_open(const char *path, AudioFile **file, AudioInfo *info);
  Error    af_open_memory(const void *from, size_t size, AudioFile **file, AudioInfo *info);
  Error    af_read(AudioFile *file, int16_t *to, size_t frames, size_t *got);
  Error    af_seek(AudioFile *file, uint32_t frame);
  uint32_t af_tell(const AudioFile *file);
  void     af_close(AudioFile *file);
  ```

  `midifile.h` has `midifile_open`, `_open_memory`, `_next`, `_seek` (in ms) and `_close`. At the end, `af_read` and `midifile_next` give `ERROR_STREAM_END`. Why: as the streams of `res2h`, and a player is a loop `while (... == OK)`. Ace gave 0 frames.

- **2026-12-31, The small choices of planning the sound files (10.2 to 10.7).** (Claude's picks, Andre agreed.)
  - They need only `res2h.1`, so they come right after 9.1.1. XM has its own `exp2f`, `log2f` and `sqrtf`. Why: `math.1` is 95 KB, and its `exp2f` calculates in `double`, slow on the P4.
  - The decoders are compiled with `-O2`, about 7 KB more; the rest with `-Os`.
  - Only full paths, as `res2h`. Over the limit (MOD and `.mid` 4 MB, XM 8): `ERROR_FILE_TOO_BIG`.
  - A read that fails halfway gives what it has, and the error comes with the next one.
  - A MOD file whose last samples are cut off opens, with silence there. Why: common online.
  - `midifile_next` gives only what the synthesizer can use, whole and with the first byte; messages from `F0` over 256 bytes are skipped. After a jump it also gives the file's own instruments from before that place.
  - Ace's tests and small files come along, in the emulator. The board measures 10 s of MP3, MOD and XM: over half a core the test fails, and Andre decides.
  - **New sound files for tests come from the Internet, not made by us** (Andre), with a license that lets us keep them: CC0 or public domain. Only what needs an exact answer, such as a broken `.mid`, is a few bytes in the test.

- **2027-01-01, Reading WAV files (10.2).** (Claude's.) `wavfile_seek` forgets an error that waits for the next read, since it was of the old place. `wavfile_open_memory` with NULL is `ERROR_BAD_REQUEST`. A read that fails halfway is tested by a program with `source.c` and `wavfile.c` compiled in, and a read that fails when told, since no real file does.

- **2027-01-01, Reading MIDI files (10.6).** (Claude's.) Behavior: `doc/developer/soundfiles.md` "midifile.h".
  - A jump also gives back a bank chosen after the last instrument, and the parameter that a next `Bn 6` would change. Why: without them the messages after the jump would mean something else.
  - After `Bn 121` it gives expression 127, pedal 0 and bend 8192, not nothing. Why: the synthesizer may have others, from before the jump.
  - Data with the top bit on, and a first byte `F1` to `F6` or `F8` to `FE`, make the track wrong. A cut track ends at its last whole event, for the length too.
  - Over 65,535 tracks is `ERROR_SOUND_FORMAT`. Without `info`, opening doesn't go through the song, since only the length needs it.
  - Measured on the Nano: a file of 4,000 KB opens, one of exactly 4 MB is `ERROR_NO_MEMORY`, since `malloc` needs a piece larger than the block. The limits of MOD and XM will meet the same.

- **2027-01-01, Reading MP3 files (10.3).** (Claude's.) Unlike WAV's, `mp3_seek` reads the file, so it returns an error of it, and reading goes on from the new place. An error while reading is returned before what was read with it is decoded, and nothing is lost. The board's speed test carries its music inside the program, since the board's `/rom` has no files of the tests. Measured there: 5% of one core.

- **2027-01-01, Reading MOD files (10.4).** (Claude's.) `mod_sniff` is in a header of its own, `mod-sniff.h`, so that `mod.h` has only what the library exports. As in Ace, the 4 MB limit is of the module as its header says, not of the file. Measured on the Nano: under 1% of one core.

- **2027-01-01, Reading XM files (10.5).** (Claude's.) Behavior: `doc/developer/soundfiles.md` "xmfile.h".
  - `xm-repair.c` goes through the file before libxm, and repairs or refuses it. Why: libxm trusts the lengths in a file, and read and wrote outside of its memory with damaged ones; its files stay unchanged. The cost: opening from memory works on a copy for a moment.
  - After a seek, `xm_change_sample_rate` (`libxm-play.c`) converts the rest of the tick to the new rate. Why: without it, as in Ace, the song went on up to 20 ms off.
  - Up to 255 channels, as libxm, not only FastTracker's 32. Why: newer programs write them, and they play.
  - `sqrtf` is the processor's instruction on the three processors, which needs `-fno-math-errno`. `log2f` is called only for S3M, which the reader refuses, but `load.c` needs it to link.
  - Measured on the Nano: 13% of one core with 8 channels, and 0.39 s to open a song of 213 s.

- **2026-12-30, The settings (7.14.5).** (Claude's.) Behavior: `doc/internals/audio.md`.
  - `rate` and `channels` aren't listed without a speaker. Why: a value that is listed and gives `ERROR_GONE` would make `cat /dev/audio/settings` fail.
  - The volume goes to the driver when it begins to play, and before the next piece after a change. Why: the thread exists only from the first sound on, and it alone changes the driver.
  - After a button, the volume isn't sent back to the driver. Why: it could undo the next turn of a knob.
  - `settings.c` is declared in `audio.h`. Why: a `settings.h` in that folder would hide the kernel's.
  - Its test runs on the board only by hand (mark `skip`). Why: it checks only software, and takes 15 s of a list near its limit.

- **2027-01-01, Any format through `audiofile` (10.7).** (Claude's.) A RIFF file that isn't a WAV is refused by `audiofile` itself: Ace passed it to the WAV reader for the same error. `file_channels` is 0 for MOD and XM. Behavior: `doc/developer/soundfiles.md` "audiofile.h". Measured on the Nano: `soundfiles.1` has 80 KB stripped, and adds about 9 ms to a program's start.

## Open design questions

None.

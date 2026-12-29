# audio

The module `audio` (task 7.14), above the driver `sound` (`design.md` "Sound"; `drivers.md`): it plays what programs write, all at once. Decided before: DECISIONS "The kernel mixes sound", "Sound: samples, a synthesizer and the beep", "The synthesizer and the beep are in the kernel module", "The volume stays in the sound driver", "A module reads and saves its own settings".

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
- **An instrument** is two waves, each with its ADSR, and how one bends the other: the numbers of an AdLib instrument, about 11 bytes. Noise is a wave of an instrument, such as a snare or an explosion.
- **MP3** is decoded outside the kernel, by a program or library that writes WAV to `data`.

## Code map

Begun by 7.14.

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
  - When a program closes a stream, ends or crashes, its notes fade out, and the samples already written play to the end.
  - When the sum is too loud, the mixer turns it down for a moment, as Ace's does.
  - If the driver `sound` fails, programs go on at the same pace, in silence, until it is back.
  - The largest numbers of notes and streams are set after measuring on the board; the aim is at least 16 notes and 4 streams of samples.
  - `settings` has `volume`, which is saved, and, read-only, how many streams are open and how many notes sound.

## Open design questions

- A program that beeps and ends at once: do its notes that fade by themselves play to the end? With "its notes fade out" the beep could be cut short. (Claude's proposal, not agreed yet: yes, and only the notes that would sound forever are let go.)
- For the plan: which set of AdLib instruments for MIDI's 128 and the drums, with a license that lets us copy it; the exact bytes of our "system exclusive" message, with the noise wave; whether Ace's synthesizer (`../ace-of-clubs/kernel/audio/synth_core.c`) helps, since it has no FM.
- To measure on the board: the time that notes and streams take, for their largest numbers.

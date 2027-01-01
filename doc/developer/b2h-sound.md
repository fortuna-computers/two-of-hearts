# b2h-sound.h

Sound: samples and notes that the program makes, the computer's volume, and a beep (`library/base2h/sound.h`). The
program never sees a WAV header or a MIDI message.

```c fragment
#include "base2h/base2h.h"
```

It is in `base2h.1`, in `/rom/lib`. A program that uses it also names `res2h.1`, which it needs:
[how a program is linked](README.md#building-it).

- [What holds for all](#what-holds-for-all)
- [Samples](#samples)
- [Notes](#notes)
- [The volume](#the-volume)
- [The beep](#the-beep)
- [Example](#example)
- [What isn't here](#what-isnt-here)

## What holds for all

**All that plays is mixed**, from all programs. What is heard comes 30 ms after it was written. Without a speaker,
programs notice nothing ([without a speaker](../internals/audio.md#without-a-speaker)).

**Errors** are the kernel's [`Error`](../user/api.md#errors). Each open may also give `ERROR_NO_MEMORY`.

## Samples

```c fragment
Error b2h_sound_open(int rate, int channels, int bits, B2hSound **sound);
Error b2h_sound_write(B2hSound *sound, const void *samples, size_t size,
                      uint32_t limit_ms);
void b2h_sound_close(B2hSound *sound);
Handle *b2h_sound_handle(B2hSound *sound);
```

### b2h_sound_open

Begins to play samples of this format:

| | |
|---|---|
| `rate` | samples a second, 8,000 to 48,000 |
| `channels` | 1, or 2: left and right in turn. The speaker is one, and hears both added up |
| `bits` | 8, unsigned, or 16, signed, with the low byte first |

Returns `OK` and `*sound`, which is NULL after an error. `ERROR_SOUND_FORMAT`: another format. `ERROR_TOO_MANY_OPEN`: 8
are playing, those that were closed and haven't ended yet included.

### b2h_sound_write

Plays these samples after those that were written before. `size` is in **bytes**, not samples. It waits while the
computer has 200 ms of them, at most `limit_ms`: 0 only tries, `FOREVER` has no limit. Sound that isn't written in time
is silence.

Returns `OK` when all are in. `ERROR_TIME_LIMIT`: the limit passed. `ERROR_INTERRUPTED`: a
[message came](../internals/process.md#being-interrupted) before any byte was in; once one is in, the library writes the
rest. After `ERROR_TIME_LIMIT` a part may be in, and how much isn't said. So write whole samples of all channels, and use
`FOREVER` unless the sound may be cut there.

### b2h_sound_close

Ends it. What was written still plays, also after the program ends. NULL does nothing.

### b2h_sound_handle

For [`res2h_wait`](res2h.md#res2h_wait) with `WAIT_WRITE`, which is ready when a write would take something. Good until
the close.

## Notes

The computer plays them with the instruments of its synthesizer. One `B2hNotes` plays one instrument at a time; open
more to play several together. The program keeps the time.

```c fragment
Error b2h_sound_notes_open(B2hNotes **notes);
Error b2h_sound_notes_instrument(B2hNotes *notes, B2hInstrument instrument);
Error b2h_sound_notes_play(B2hNotes *notes, int note, int strength);
Error b2h_sound_notes_let_go(B2hNotes *notes, int note);
void b2h_sound_notes_close(B2hNotes *notes);
```

| | |
|---|---|
| `b2h_sound_notes_open` | `OK` and `*notes`, which is NULL after an error. `ERROR_TOO_MANY_OPEN`: 8 are open. The place of one that was closed is free after a few milliseconds |
| `b2h_sound_notes_instrument` | of the notes that are played from now on. At first it is the piano |
| `b2h_sound_notes_play` | starts a note. `note`: 0 to 127, 60 is middle C, and each one more is a semitone up. `strength`: 1 to 127, how hard the key is struck |
| `b2h_sound_notes_let_go` | lets the note go. It fades, as its instrument does. Some, such as the piano, also fade while held |
| `b2h_sound_notes_close` | lets all go, and they fade. NULL does nothing |

A number out of range is `ERROR_BAD_REQUEST`. A write that the computer doesn't take within 1 s is `ERROR_TIME_LIMIT`.

**Instruments** are the 128 of MIDI, in its order from 0: `B2H_PIANO`, `B2H_CHURCH_ORGAN`, `B2H_FLUTE`,
`B2H_VIOLIN`, `B2H_TRUMPET` and so on, in `library/base2h/instruments.h`. Their
[list](../internals/audio.md#the-ready-made-instruments) has the numbers. After them comes `B2H_BEEP`, of the computer's
own bank.

## The volume

It is the whole computer's, and it is kept through restarts. A program that wants only its own sound lower writes lower
samples, or strikes its notes less.

```c fragment
Error b2h_sound_get_volume(int *volume);
Error b2h_sound_set_volume(int volume);
Error b2h_sound_mute(bool mute);
```

`volume` is 0 to 100; another is `ERROR_BAD_REQUEST`. `b2h_sound_mute(true)` silences all without losing the volume,
until `b2h_sound_mute(false)`, a button or knob of the speaker, or a restart.

## The beep

```c fragment
Error b2h_sound_beep(void);
```

A short beep. It never waits, and goes on after the program ends. Most programs can ignore the error:
`ERROR_TOO_MANY_OPEN` when 8 streams of notes are open.

## Example

A chord on the organ, then half a second of a square wave of 500 Hz:

```c
#include <stdint.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define RATE 8000

int main(void)
{
    static const int chord[] = { 60, 64, 67 };
    static uint8_t square[RATE / 2];
    B2hNotes *notes;
    B2hSound *sound;

    if (b2h_sound_notes_open(&notes) != OK)
        return 1;
    b2h_sound_notes_instrument(notes, B2H_CHURCH_ORGAN);
    for (int i = 0; i < 3; i++)
        b2h_sound_notes_play(notes, chord[i], 100);
    res2h_wait(NULL, 0, 1000); /* a sleep */
    b2h_sound_notes_close(notes);

    for (int i = 0; i < RATE / 2; i++)
        square[i] = i % 16 < 8 ? 192 : 64;
    if (b2h_sound_open(RATE, 1, 8, &sound) != OK)
        return 1;
    b2h_sound_write(sound, square, sizeof square, FOREVER);
    b2h_sound_close(sound);
    return 0;
}
```

`test/programs/try-sound.c` plays a part for each function.

## What isn't here

Drums, bending a note, the pedal, several channels and a program's own instrument are
[MIDI messages](../internals/audio.md#midi-messages), written to `/dev/audio/midi` with `res2h`. A drum, on channel 10:

```c fragment
static const uint8_t snare[] = { 0x99, 38, 100 };
Stream *midi;

if (res2h_stream_open("/dev/audio/midi", OPEN_WRITE, &midi, 0) == OK) {
    res2h_stream_write(midi, snare, sizeof snare, NULL, FOREVER);
    res2h_stream_close(midi);
}
```

A sound file is read with [`soundfiles`](soundfiles.md).

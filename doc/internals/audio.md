# Audio

The code of the kernel module `audio` is in `kernel/audio/`. Of it, only the synthesizer is built, with
its tests: no program can play a sound yet.

- [Instruments](#instruments)
- [The waves](#the-waves)
- [Two waves](#two-waves)
- [Pitch](#pitch)
- [Loudness](#loudness)
- [Envelopes](#envelopes)
- [Voices](#voices)
- [synth.h](#synthh)
- [Inside](#inside)
- [Tests](#tests)

The synthesizer turns notes into samples, with instruments made of the same numbers as those of the AdLib
sound card, so instruments made for it can be used. It follows how that card's chip works, without being an
exact copy, and adds noise.

```
wave 1 --bends--> wave 2 --> heard        or    wave 1 --+--> heard
  each with its own envelope and level          wave 2 --+
```

## Instruments

An `Instrument` has 27 bytes, without gaps:

| Byte | |
|---|---|
| 0 | the kind: 0x01 double, both halves play; 0x02 fixed, always the same note |
| 1 | that note |
| 2 | how far out of tune the second half is, in 1/64 of a semitone; 128 is not at all |
| 3 to 14 | the first half |
| 15 to 26 | the second half |

A `Half` is two waves. Its 12 bytes are in the order of a `.sbi` file: of each pair, first the wave that
bends, then the one that is heard.

| Bytes | |
|---|---|
| 0, 1 | 0x80 tremolo; 0x40 vibrato; 0x20 holds; 0x10 faster when high; bits 0-3 the [multiple](#pitch) |
| 2, 3 | bits 6-7 quieter when high; bits 0-5 how much quieter, in 0.75 dB |
| 4, 5 | attack in the upper 4 bits, decay in the lower |
| 6, 7 | sustain in the upper 4 bits, release in the lower |
| 8, 9 | the [wave](#the-waves), 0 to 8. A higher number plays as 0 |
| 10 | bits 1-3 feedback; bit 0: the waves are added up |
| 11 | semitones, -128 to 127, added to the note |

Unknown bits are ignored: any 27 bytes are an instrument that can be played.

## The waves

| | |
|---|---|
| 0 | a sine |
| 1 | only its positive half, then silence |
| 2 | both halves, positive |
| 3 | the first quarter of each half, positive, then silence |
| 4 | a whole sine in half of the time, then silence |
| 5 | the same, positive |
| 6 | a square |
| 7 | falls from the top by 96 dB in half a period, then the same backwards, negative |
| 8 | noise: a random value for each 1/16 of the period, so higher notes hiss higher |

## Two waves

- **Bent**: at its loudest, the first wave moves the second by up to 4 periods, back and forth. The first
  isn't heard, only what it does. The louder it is, the more frequencies there are.
- **Added up**: both are heard.
- **Feedback**: the first wave is also bent by itself, by the average of its last two samples: 0, 1/32,
  1/16, 1/8, 1/4, 1/2, 1 or 2 periods at its loudest.

## Pitch

MIDI's note 69 is 440 Hz. The note, the half's semitones, how far out of tune it is and the bend are added
up. Each wave then plays the multiple of that frequency:

| In the instrument | 0 | 1 to 10 | 11 | 12, 13 | 14, 15 |
|---|---|---|---|---|---|
| Times | 1/2 | the number | 10 | 12 | 15 |

A wave over half the rate of the samples is silent. **Vibrato** moves the pitch 7 cents up and down, 6.1
times a second. All waves with it move together.

## Loudness

Loudness is counted as *quietness*, what is missing from the loudest. Each 256 halve the sound (6 dB), and
from 4096 on (96 dB) it is silent. What makes a wave quieter is only added up:

- the level in the instrument;
- "quieter when high", for each octave above 48.6 Hz: 0 none, 1: 3 dB, 2: 1.5 dB, 3: 6 dB;
- the envelope;
- **tremolo**: 0 to 1 dB and back, 3.7 times a second, together in all waves;
- the note's quietness and its channel's, only in waves that are heard, so that a softer note keeps its
  sound.

A wave at its loudest gives samples of up to 4096 (`WAVE_LOUDEST`), 1/8 of the loudest that the speaker
plays. A note has up to 4 such waves. The sum of many can be over 32767: limiting it is for whoever asks for
the samples.

## Envelopes

Each wave rises from silence to its loudest (attack), falls to the sustain level (decay), and:

- with "holds", stays there until the note is let go, and then falls (release);
- without it, goes on falling, at the speed of the release, also while the note is held.

A note that is let go during its attack falls from where it is. The sustain level is 3 dB for each step; 15
is 93 dB.

The speeds of the attack, decay and release are numbers from 0 to 15. 0 never moves: with an attack of 0 the
wave is never heard, and with a release of 0 a note that was let go goes on until it is stopped or taken. An
attack of 15 is at once. The others become a *rate*, 4 times the number, plus a part for the pitch, 63 at
most:

- K is twice the octave (C4, note 60, is in octave 4), plus 1 from G up; 0 to 15.
- The part is K with "faster when high", else K / 4.

At rate 4 the attack takes 2,826 ms, and falling by 96 dB takes 39,281 ms. Each 4 more halve the times, and
the rates in between are 5/4, 6/4 and 7/4 as fast. An attack is an exponential, and the rest straight lines
in dB.

## Voices

A *voice* plays one half of an instrument, so a double note takes two. There are `AUDIO_VOICES` in
[`platform_limits.h`](platform.md#platform_limitsh). A voice is free again when its waves are silent for good.

When none is free, a new note takes one, in this order:

1. the second half of the oldest double note that still has both;
2. the oldest note that was already let go;
3. the oldest note.

What was heard of a voice that is taken or stopped goes to 0 in a straight line, in 1 ms, so that it doesn't
click.

## synth.h

```c fragment
Synth *synth = synth_init(mem_alloc(synth_size(32)), 32, 48000);
const Note note = { .owner = stream, .channel = 0, .key = 60,
                    .instrument = &piano };

synth_start(synth, &note);
synth_add(synth, samples, 240);
synth_let_go(synth, stream, 0, 60);
```

There is no lock: one thread uses all of it.

In the functions with an owner and a channel, only the notes with both are meant. `SYNTH_ALL` in place of a
channel or key is all of them. The owner is only compared, never read, so notes that fade can go on after it
is gone.

### Note

```c fragment
typedef struct {
    const void *owner;
    uint8_t channel, key;
    const Instrument *instrument;
    unsigned quietness;
    unsigned channel_quietness;
    int bend;
} Note;
```

- `key`: MIDI's number, 0 to 127.
- `instrument`: copied, so it may change or go away afterwards.
- `quietness`, `channel_quietness`: [added up](#loudness). Only the second can be changed later.
- `bend`: in 1/256 of a semitone (`BEND_SEMITONE`).

### synth_size

```c fragment
size_t synth_size(unsigned voices);
```

How much memory `synth_init` needs. About 16 KB of it are the periods of the waves.

### synth_init

```c fragment
Synth *synth_init(void *memory, unsigned voices, unsigned rate);
```

Prepares a synthesizer without notes in this memory, which must stay until nobody uses it. `voices`: at
least 2. `rate`: samples in a second, 8000 to 48000.

### synth_start

```c fragment
void synth_start(Synth *synth, const Note *note);
```

Starts a note, which [may take the voice](#voices) of another. The same key can sound more than once.

### synth_let_go

```c fragment
void synth_let_go(Synth *synth, const void *owner, int channel, int key);
```

Lets go all the notes with this key: from now on they fall, at the speed that their instrument says.

### synth_stop

```c fragment
void synth_stop(Synth *synth, const void *owner, int channel);
```

Silence at once, but for the 1 ms without a click.

### synth_set_quietness

```c fragment
void synth_set_quietness(Synth *synth, const void *owner, int channel,
                         unsigned channel_quietness);
```

Changes `channel_quietness` of the notes that sound. The next ones have what their `Note` says.

### synth_set_bend

```c fragment
void synth_set_bend(Synth *synth, const void *owner, int channel, int bend);
```

The same for `bend`.

### synth_notes

```c fragment
unsigned synth_notes(const Synth *synth);
```

How many notes sound, those that were let go and still fade included. A double note is one.

### synth_add

```c fragment
void synth_add(Synth *synth, int32_t *samples, unsigned count);
```

Makes the next `count` samples and **adds** them to those in `samples`, so clear it first. Any `count` gives
the same sound.

## Inside

All the arithmetic is with integers. `synth-tables.c` has the quarter of a sine, as quietness, and the powers
of two that turn quietness into a number to multiply by. From them `synth_init` makes a period of 1024 points
of each wave.

Envelopes, tremolo and vibrato move once in 8 samples, all at the same time. A note begins, and any change
counts, from the next 8 on.

On the Nano `synth.c` is compiled for speed (`-O2`, in `platform/nano/kernel.cmake`), unlike the rest.

## Tests

- `test/kernel/audio-synth.c` measures the sound: pitch, waves, envelopes, loudness and voices. Only in the
  emulator: it is too large, and too slow, for the board.
- `test/kernel/audio-same.c` compares a checksum of the samples of 500 random notes, on both, so the board
  gives the same sound as the emulator. After a change of the sound, it prints the new checksum.
- `test/nano/audio-speed.c` measures the time of 5 ms of sound with all the voices, while the drivers run.
  The average must be under 1,000 µs, or 1,250 if there is only noise.

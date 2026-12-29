# The synthesizer (7.14a)

Goal: `kernel/audio/synth.c`, which turns instruments and notes into samples, and its speed on the board. No device, stream or MIDI yet. It needs nothing.

Decisions: `modules/kernel/audio.md` "Instruments are AdLib's, plus a noise wave", "Double instruments play both halves", "The bytes of an instrument", "The plan of `audio`".

Write it from the facts below. Never copy code or tables from an emulator of the chip (Nuked, MAME, DOSBox): their licenses.

## Interface (`kernel/audio/synth.h`)

```c
/* Two waves that bend one another, or are added up. In the order of a .sbi file: each pair is first
 * the wave that bends (modulator), then the one that is heard (carrier). */
typedef struct {
    uint8_t flags[2];           /* 0x80 tremolo, 0x40 vibrato, 0x20 holds, 0x10 faster when high; bits 0-3 multiple */
    uint8_t level[2];           /* bits 6-7 quieter when high; 0-5 how much quieter, in 0.75 dB */
    uint8_t attack_decay[2];
    uint8_t sustain_release[2];
    uint8_t wave[2];            /* 0 to 7, AdLib's; 8 noise */
    uint8_t feedback;           /* bits 1-3 how much the first bends itself; bit 0 set: added up, not bent */
    int8_t offset;              /* semitones */
} Half;

/* The 27 bytes of a program's own instrument, without gaps. */
typedef struct {
    uint8_t kind;  /* INSTRUMENT_DOUBLE, INSTRUMENT_FIXED */
    uint8_t note;  /* with INSTRUMENT_FIXED: always this one */
    uint8_t tune;  /* of the second half, in 1/64 of a semitone; 128: none */
    Half half[2];
} Instrument;
```

The synthesizer has a fixed number of *voices*, each playing one half; a double note takes two. Its owner is an opaque pointer (a stream) and a channel. Functions, with names to choose: init with memory for N voices and the rate; start a note (owner, channel, key, instrument, level, bend); let go (key); let go all of an owner or channel; stop at once; change the level or the bend of a channel's notes; how many notes sound; add N samples to an `int32_t` buffer. A note copies the instrument, so its owner may go away. One thread uses it all: no lock.

## The arithmetic

All with integers, as the chip: attenuations in the log domain are added, and a table turns them into a sample. Tables are made once at init or are `const`: a quarter sine as attenuation (256 entries), and powers of two (256).

- **Pitch**: a 32-bit phase per voice; the step comes from the frequency of the note (A4 = 69 = 440 Hz), with offset, tune and bend, times the multiple: 0 is 1/2, 1 to 10 themselves, 11: 10, 12 and 13: 12, 14 and 15: 15. A step over half the rate is silent.
- **Waves**: 0 sine; 1 only its positive half; 2 both halves positive; 3 the first quarter of each half, repeated; 4 sine at twice the speed, in the first half of the period; 5 the same, positive; 6 square; 7 falling exponential, with its sign. 8, ours: noise, a random value held for 1/16 of the period, so higher notes hiss higher. From a shift register, not `random_bytes`.
- **Bending**: the full output of the first moves the phase of the second by up to 4 periods. Feedback, over the average of its last two outputs: 0, 1/32, 1/16, 1/8, 1/4, 1/2, 1, 2 periods at full output.
- **Level**: 0.75 dB for each step. Quieter when high (bits 6-7): 0 none, 1: 3 dB, 2: 1.5 dB, 3: 6 dB for each octave above 48.6 Hz.
- **Envelope**: 0 to 96 dB. Rate = 4 x the number in the instrument (0: never moves) + a part for the pitch: with K = 2 x octave + (1 from G up), 0 to 15 (C4 is octave 4), K if flag 0x10 is set, else K / 4. At most 63. At rate 4 the attack takes 2,826 ms and 96 dB of decay or release 39,281 ms; each 4 more halves that, and in between it goes by 4/4, 5/4, 6/4, 7/4. Attack number 15 is immediate. The attack rises as an exponential (each step takes away a part of what is missing), the others are straight lines in dB.
- **Sustain**: 3 dB a step; 15 is 93 dB. With flag 0x20 it stays there until it is let go; without it, it goes on falling at the release rate, also while held.
- **Tremolo** 3.7 Hz, 1 dB; **vibrato** 6.1 Hz, 7 cents. One of each for all voices.
- Envelopes, tremolo and vibrato may move once in 8 samples. If that clicks in a fast attack, less.
- A voice is free when it is let go, or can't hold, and is under -96 dB; then its note counts no more.
- One voice at full level has 1/8 of the full scale. A constant, to be tuned by ear in 7.14d.

**No free voice** for a new note, in this order: the second half of the oldest double note that still has it; the oldest note already let go; the oldest note. A voice that is taken fades in 1 ms, so that it doesn't click.

## The speed

`test/nano/audio-speed.c`: a piece of 240 samples with 32 voices, all with the waves, bending, feedback, tremolo and vibrato on, while the drivers run. Log the average and the slowest in µs.

The whole audio may take a quarter of a core: 1,250 µs of each 5 ms. The mixer needs up to about 250 (7.14c measures it), so the aim here is 1,000.

If it's over: look first at what runs for each sample (a loop for each combination of bent and added, tables in internal RAM). **If 32 voices still don't fit, stop, commit what works and ask Andre**; an unattended session leaves the task to him, with the numbers. Write the numbers in `modules/kernel/audio.md`.

`platform_limits.h`, all three: `AUDIO_VOICES` (32; 8 in `test/small`).

## Tests

`test/kernel/audio-synth.c`, both platforms:

- Pitch of a pure sine by counting crossings: 27.5 Hz, 440, 4,186; each multiple, offset, tune, bend; a step over half the rate.
- Every wave against its formula, within 1%. Noise: no period, average near 0, more crossings for a high note.
- Bent: with no level in the first wave, the second is a pure sine; with it, there are other frequencies. Added: both are there. Each feedback stays within the range.
- Envelope: the time of rates 4, 8, 20, 40 and attack 15, within 5%; the sustain level; holding and not holding; let go in the middle of the attack; rate 0; the part for the pitch.
- Level, quieter when high, tremolo and vibrato depth and speed.
- Voices: 16 double notes in 32; the 17th takes a second half, not a note; then the order above; no jump over a limit when one is taken; an owner let go or stopped.
- Every value of every byte of an instrument, at random, 10,000 times: no crash, nothing out of range (`make test-memory` too).

`make test-all`.

## Documents

`doc/internals/audio.md`: begin it, with the instrument's bytes, the waves and the synthesizer. Add it to `README.md`'s list. `platform.md` if it lists the limits. The Code map in `modules/kernel/audio.md`: begin it.

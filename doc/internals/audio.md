# Audio

The kernel module `audio` (`kernel/audio/`) plays what programs write in `/dev/audio`, all at once:
samples in `/dev/audio/data`, and notes in `/dev/audio/midi`. The volume is in `/dev/audio/settings`.

- [From a program](#from-a-program)
- [/dev/audio/data](#devaudiodata)
- [/dev/audio/midi](#devaudiomidi)
- [/dev/audio/settings](#devaudiosettings)
- [Without a speaker](#without-a-speaker)
- [The mixer](#the-mixer)
- [Looking at it](#looking-at-it)
- [The synthesizer](#the-synthesizer)
- [Instruments](#instruments)
- [The waves](#the-waves)
- [Two waves](#two-waves)
- [Pitch](#pitch)
- [Loudness](#loudness)
- [Envelopes](#envelopes)
- [Voices](#voices)
- [MIDI messages](#midi-messages)
- [A program's own instrument](#a-programs-own-instrument)
- [The ready-made instruments](#the-ready-made-instruments)
- [synth.h](#synthh)
- [midi.h](#midih)
- [instrument.h](#instrumenth)
- [beep.h](#beeph)
- [Inside](#inside)
- [Tests](#tests)

## From a program

A beep takes one call of [`beep.h`](#beeph):

```c fragment
beep();
```

A program's own instrument is an [`Instrument`](#a-programs-own-instrument), from which
[`instrument_to_midi`](#instrument_to_midi) makes the message that the program writes before its notes:

```c fragment
uint8_t message[MIDI_INSTRUMENT_SIZE];
static const uint8_t note[] = { 0xc0, 5, 0x90, 69, 127 };
Stream *notes;

instrument_to_midi(MIDI_INSTRUMENT, 5, &sine, message);
stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0);
stream_write(notes, message, sizeof message, NULL, FOREVER);
stream_write(notes, note, sizeof note, NULL, FOREVER);
```

Anything else is written to the paths below.

## /dev/audio/data

Whoever writes a WAV file there is heard. Each open is a stream of its own, with its own format, so
programs, or one program, can play several at once.

```c fragment
Stream *song, *sound;
char piece[4096];
size_t got;

stream_open("/sd/song.wav", OPEN_READ, &song, 0);
stream_open("/dev/audio/data", OPEN_WRITE, &sound, 0);
while (stream_read(song, piece, sizeof piece, &got, FOREVER) == OK)
    stream_write(sound, piece, got, NULL, FOREVER);
stream_close(sound); /* what was written plays to its end */
```

A program that makes the samples, and doesn't know how many there will be, writes a header with the largest
size. It then means "until the close":

```c fragment
/* 48,000 samples a second, one channel, 16 bits */
static const uint8_t header[] =
    "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x80\xbb\0\0"
    "\0\x77\1\0\2\0\x10\0data\xff\xff\xff\xff";

stream_write(sound, header, sizeof header - 1, NULL, FOREVER);
while (playing)
    stream_write(sound, samples, make_samples(samples), NULL, FOREVER);
stream_close(sound);
```

- **What it plays**: samples of 8 or 16 bits, without compression, in 1 or 2 channels, 8,000 to 48,000 a
  second. Anything else is `ERROR_SOUND_FORMAT`, from the write that completes the wrong part of the header,
  and from each one after it.
- **The header** can be cut anywhere. Parts other than `fmt ` and `data` are skipped. The size of the whole
  file and the bytes in a second aren't looked at.
- **After the samples**, as many as `data` says, the rest is taken and thrown away. Half a sample at the end,
  too.
- **It holds 200 ms.** A write waits while it is full, so a player needs no clock.
- **It begins to play** when it has 20 ms, or all that will come. One that runs dry is silent until it has
  20 ms again. At its end, and when it runs dry, the sound goes to 0 in 1 ms, so that it doesn't click.
- **The close** never waits, and what was written still plays to its end. A flush does nothing.
- **Another rate** than the speaker's becomes a straight line between each two samples. Two channels become
  their average.

| Error | |
|---|---|
| `ERROR_TOO_MANY_OPEN` | from the open: 8 streams (`AUDIO_SAMPLE_STREAMS`) are open, or still play after their close |
| `ERROR_NOT_SUPPORTED` | from the open: without `OPEN_WRITE`. So `do resolver find` can't look at it |
| `ERROR_NO_MEMORY` | from the first open, or from the write that completes the header |
| `ERROR_SOUND_FORMAT` | from a write, as above |

What is heard comes 30 ms after it was taken from the stream, on the Nano and in the emulator: the driver
holds that much.

## /dev/audio/midi

Whoever writes [MIDI messages](#midi-messages) there plays notes, mixed with the samples. Each open is a
stream of its own, with its own 16 channels and [own instruments](#a-programs-own-instrument). A chord:

```c fragment
static const uint8_t chord[] = { 0xc0, 19, /* a church organ */
                                 0x90, 60, 100, 0x90, 64, 100, 0x90, 67, 100 };
static const uint8_t end[] = { 0xb0, 123, 0 };
Stream *notes;

stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0);
stream_write(notes, chord, sizeof chord, NULL, FOREVER);
thread_sleep(1000);
stream_write(notes, end, sizeof end, NULL, FOREVER);
stream_close(notes);
```

A beep, which ends by itself, so nobody has to wait for it. [`beep()`](#beeph) does this; another note is
played the same way:

```c fragment
static const uint8_t beep[] = { 0xb0, 0, 1, 0xc0, 0, 0x90, 81, 100 };

stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0);
stream_write(notes, beep, sizeof beep, NULL, FOREVER);
stream_close(notes);
```

- **When**: a message counts from the next piece on, at most 5 ms later, and is heard 30 ms after that, since
  the driver holds that much. The program keeps the time of a melody.
- **No byte is an error.** What isn't understood is skipped.
- **It holds 1 KB** (`AUDIO_MIDI_QUEUE_SIZE`) that wasn't played yet. A write waits while it is full, for a
  piece or two.
- **The close** never waits. What was written is still played; then all notes are let go, and fade as their
  instruments say. Those that never would, with a release of 0, are stopped.
- **All streams share the [voices](#voices)** of one synthesizer.
- **The speaker** goes on with the first note. Other messages don't turn it on.

| Error | |
|---|---|
| `ERROR_TOO_MANY_OPEN` | from the open: 8 streams (`AUDIO_MIDI_STREAMS`) are open, or one was closed less than a piece ago |
| `ERROR_NOT_SUPPORTED` | from the open: without `OPEN_WRITE` |
| `ERROR_NO_MEMORY` | from the first open |

## /dev/audio/settings

A [database](database.md), the same for all who open it:

| Key | Type | |
|---|---|---|
| `volume` | int | 0 to 100, 70 at first. A number out of range becomes 0 or 100 |
| `mute` | bool | silence, without losing the volume. False at each start |
| `rate`, `channels` | int | the speaker's. Only to read |
| `streams` | int | how many streams of samples and of notes are open. Only to read |
| `notes` | int | how many notes sound, those that fade included. Only to read |

```c fragment
Database *audio;

if (db_open("/dev/audio/settings", OPEN_WRITE, &audio, NULL, 0) == OK) {
    db_set_int(audio, "volume", 40);
    db_close(audio);
}
```

- **The volume is kept** through restarts, as `audio/volume` in [`/settings/system`](settings.md). It is saved
  2 seconds after its last change. A change made there counts only from the next start on.
- **A change is heard** with the next piece, about 30 ms later. All the changes of a flush are made, or none.
- **Mute** isn't ended by a change of volume here, but it is by a button or knob of the speaker.
- **Without a speaker**, `rate` and `channels` are `ERROR_GONE`, and aren't listed.
- **[Subscribers](database.md#hearing-of-changes)** hear of `volume` and `mute`, also when a button or kshell
  changes them. Not of the others, which change all the time.

| Error | |
|---|---|
| `ERROR_NOT_FOUND` | there is no such key |
| `ERROR_FILE_READ_ONLY` | the key is only to read |
| `ERROR_WRONG_TYPE` | a value of another type |
| `ERROR_NOT_SUPPORTED` | a key can't be removed or moved |

## Without a speaker

Programs notice nothing when the driver restarts, fails, is borrowed, or was never there. Their samples are
taken at the same pace, and thrown away. When it is back, it gets [its volume](#devaudiosettings) and what
plays goes on.

After 2 seconds of silence the speaker's amplifier goes off. A stream of samples that is open but dry is
silence. A note that is held isn't, even if nothing is heard of it.

## The mixer

It adds up all that plays. If the sum is louder than the speaker can play, it turns all of it down for a
moment: what is too loud is never cut.

- Down: at once, before the first sample that is too loud, in a line from the beginning of the piece.
- Up again: in a line, from silence to full in 200 ms.

## Looking at it

The [part](parts.md) `audio` has these values:

| | |
|---|---|
| `volume`, `mute` | as in [the settings](#devaudiosettings). A change here isn't saved |
| `streams` | how many streams of samples programs have open, without those of notes |
| `notes` | how many notes sound, those that fade included |
| `playing` | something is heard, or was 2 seconds ago |
| `gaps` | how many times a piece came too late for the speaker |
| `busiest_us` | the most time that a piece took to make, of the 5 ms it plays |
| `limited` | how many pieces the mixer turned down |

`set sound.volume` changes the driver behind the module's back: it lasts until the module sends it a volume
again, after a change or when it begins to play.

Two actions try an instrument by ear, such as `do audio note 0 60 500`. They return at once, and don't take
a program's stream:

| | |
|---|---|
| `note INSTRUMENT KEY MS` | plays an [instrument](#the-ready-made-instruments), 0 to 127, or 128: the beep. It is let go after 1 to 10,000 ms |
| `drum KEY` | plays a [drum](#drums), 35 to 81. It is let go after 200 ms |

At most 8 of these sound at once; one more is `ERROR_TOO_MANY_OPEN`.

## The synthesizer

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

## MIDI messages

A program plays by writing the bytes of MIDI messages: `90 3C 50` starts middle C (3C) on channel 1, at
loudness 50 (hexadecimal). The bytes can be cut anywhere. Each stream has its own 16 channels; `n` is the
channel, from 0. To play a `.mid` file, a program reads its messages with
[`midifile.h`](../developer/soundfiles.md#midifileh).

| Message | |
|---|---|
| `9n key velocity` | a note; with velocity 0, lets it go |
| `8n key velocity` | lets go all the notes with this key on this channel |
| `Cn program` | the instrument of the next notes, 0 at first |
| `En low high` | bend: 0 to 16383, 7 bits in each byte; 8192 is none |
| `Bn 0 bank` | 1: [our bank](#our-bank); any other: MIDI's. From the next `Cn` on |
| `Bn 7 value` | volume, 100 at first; also of the notes that sound |
| `Bn 11 value` | expression, a second volume, 127 at first; the same |
| `Bn 64 value` | pedal, from 64 on: notes that are let go sound until it is lifted |
| `Bn 101 0`, `Bn 100 0`, `Bn 6 value` | how many semitones the farthest bend is, 0 to 24; 2 at first |
| `Bn 120 0` | silence at once |
| `Bn 121 0` | bend, expression and pedal as at first |
| `Bn 123 0` to `Bn 127 0` | lets all the notes go |
| `F0 7E id 09 01 F7` | silence, and everything as at first; a program's own instruments are forgotten |
| `F0 7D 32 48 ... F7` | [a program's own instrument](#a-programs-own-instrument) |

- **Anything else is skipped**, whole: other messages from `F0` to `F7` of any length, too. `F8` to `FF` may
  come inside another message and change nothing.
- **Without its first byte**: a message from `8n` to `En` may leave it out if it is that of the one before:
  `90 3C 50 40 50` is two notes. `F0` to `F7` end this.
- A first byte in the middle of a message drops the unfinished one.
- **Drums** are channel 10 (`n` is 9): the key says [which](#drums). They have no bend and no `Cn`.
- **Loudness**: velocity, volume and expression each take away 40 x log10(127 / value) dB. At 0 there is
  silence.
- **Pedal**: a key that is struck again lets go of its note that only the pedal held. `Bn 123` under the
  pedal leaves the notes to it.

## A program's own instrument

A message of 61 bytes gives the stream an instrument of the program's. It counts for the notes from then on,
on all channels, in place of MIDI's or of the one given before with this number. No other stream has it.

```
F0 7D 32 48  KIND NUMBER  54 bytes  F7
```

- `KIND` 1: `NUMBER` is an instrument of MIDI's bank, 0 to 127. 2: it is a key of the drums, 0 to 127, also
  one that had no drum.
- The 54 bytes are the 27 of an [`Instrument`](#instruments), each as its upper and then its lower 4 bits:
  `A5` is `0A 05`.
- The message is ignored if it has another length or kind, a byte over `0F` among the 54, an unknown bit in
  the instrument's kind, a wave over 8 in either half, or a fixed note over 127. Without memory for it, too,
  and then the log says so.

A sine, as instrument 5, and a note of it. Its two sustain bytes are `00 0F`: it is held at the loudest, and
ends at once:

```
F0 7D 32 48 01 05
   00 00  00 00  08 00                   not double, no fixed note, in tune
   00 01  02 01  00 00  00 00            flags, levels
   00 00  0F 00  00 00  00 0F            attack and decay, sustain and release
   00 00  00 00  00 00  00 00            waves, feedback, semitones
   00 00  00 00  00 00  00 00            the second half: none
   00 00  00 00  00 00  00 00
   00 00  00 00  00 00  00 00
F7
C0 05  90 45 7F
```

[`instrument_to_midi`](#instrument_to_midi) makes the message.

## The ready-made instruments

`Cn` has these numbers from 0. Many lists of MIDI, and the names of its files, count from 1.

| | | |
|---|---|---|
| 0 Acoustic Grand Piano | 43 Contrabass | 86 Lead 7 (5th sawtooth) |
| 1 Bright Acoustic Piano | 44 Tremolo Strings | 87 Lead 8 (Lead+Bass) |
| 2 Electric Grand Piano | 45 Pizzicato String | 88 Pad 1 (new age) |
| 3 Honky-tonk Piano | 46 Orchestral Harp | 89 Pad 2 (warm) |
| 4 Electric Piano (Rhodes) | 47 Timpani | 90 Pad 3 (polysynth) |
| 5 Electric Piano (DX-7) | 48 String Ensemble 1 | 91 Pad 4 (choir) |
| 6 Harpsichord | 49 String Ensemble 2 | 92 Pad 5 (bowed glass) |
| 7 Clavichord | 50 SynthStrings 1 | 93 Pad 6 (metal) |
| 8 Celesta | 51 SynthStrings 2 | 94 Pad 7 (halo) |
| 9 Glockenspiel | 52 Choir Aahs | 95 Pad 8 (sweep) |
| 10 Music Box | 53 Voice Oohs | 96 FX 1 (rain) |
| 11 Vibraphone | 54 Synth Voice | 97 FX 2 (soundtrack) |
| 12 Marimba | 55 Orchestra Hit | 98 FX 3 (crystal) |
| 13 Xylophone | 56 Trumpet | 99 FX 4 (atmosphere) |
| 14 Tubular Bells | 57 Trombone | 100 FX 5 (brightness) |
| 15 Dulcimer | 58 Tuba | 101 FX 6 (goblin) |
| 16 Drawbar Organ | 59 Muted Trumpet | 102 FX 7 (echo drops) |
| 17 Percussive Organ | 60 French Horn | 103 FX 8 (star-theme) |
| 18 Rock Organ | 61 Brass Section | 104 Sitar |
| 19 Church Organ | 62 Synth Brass 1 | 105 Banjo |
| 20 Reed Organ | 63 Synth Brass 2 | 106 Shamisen |
| 21 Accordion | 64 Soprano Sax | 107 Koto |
| 22 Harmonica | 65 Alto Sax | 108 Kalimba |
| 23 Tango Accordion | 66 Tenor Sax | 109 Bag Pipe |
| 24 Acoustic Guitar (nylon) | 67 Baritone Sax | 110 Fiddle |
| 25 Acoustic Guitar (steel) | 68 Oboe | 111 Shanai |
| 26 Electric Guitar (jazz) | 69 English Horn | 112 Tinkle Bell |
| 27 Electric Guitar (clean) | 70 Bassoon | 113 Agogo |
| 28 Electric Guitar (muted) | 71 Clarinet | 114 Steel Drums |
| 29 Overdriven Guitar | 72 Piccolo | 115 Woodblock |
| 30 Distortion Guitar | 73 Flute | 116 Taiko Drum |
| 31 Guitar Harmonics | 74 Recorder | 117 Melodic Tom |
| 32 Acoustic Bass | 75 Pan Flute | 118 Synth Drum |
| 33 Electric Bass (finger) | 76 Blown Bottle | 119 Reverse Cymbal |
| 34 Electric Bass (pick) | 77 Shakuhachi | 120 Guitar Fret Noise |
| 35 Fretless Bass | 78 Whistle | 121 Breath Noise |
| 36 Slap Bass 1 | 79 Ocarina | 122 Seashore |
| 37 Slap Bass 2 | 80 Lead 1 (square) | 123 Bird Tweet |
| 38 Synth Bass 1 | 81 Lead 2 (sawtooth) | 124 Telephone Ring |
| 39 Synth Bass 2 | 82 Lead 3 (calliope) | 125 Helicopter |
| 40 Violin | 83 Lead 4 (chiffer) | 126 Applause |
| 41 Viola | 84 Lead 5 (charang) | 127 Gun Shot |
| 42 Cello | 85 Lead 6 (Voice) |  |

### Drums

By key, on channel 10. The others are silent.

| | | |
|---|---|---|
| 35 Acoustic Bass Drum | 51 Ride Cymbal 1 | 67 High Agogo |
| 36 Bass Drum 1 | 52 Chinese Cymbal | 68 Low Agogo |
| 37 Slide Stick | 53 Ride Bell | 69 Cabasa (ours) |
| 38 Acoustic Snare | 54 Tambourine | 70 Maracas |
| 39 Hand Clap | 55 Splash Cymbal | 71 Short Whistle |
| 40 Electric Snare | 56 Cowbell | 72 Long Whistle |
| 41 Low Floor Tom | 57 Crash Cymbal 2 | 73 Short Guiro |
| 42 Closed High-Hat | 58 Vibraslap | 74 Long Guiro |
| 43 High Floor Tom | 59 Ride Cymbal 2 | 75 Claves |
| 44 Pedal High Hat | 60 High Bongo | 76 Hi Wood Block |
| 45 Low Tom | 61 Low Bongo | 77 Low Wood Block |
| 46 Open High Hat | 62 Mute high conga | 78 Mute Cuica |
| 47 Low-Mid Tom | 63 Open High Conga | 79 Open Cuica |
| 48 Hi-Mid Tom | 64 Low Conga | 80 Mute Triangle |
| 49 Crash Cymbal 1 | 65 High Timbale | 81 Open Triangle |
| 50 High Tom | 66 Low Timbale |  |

### Our bank

After `Bn 0 1`. An instrument that it doesn't have plays as 0.

| | |
|---|---|
| 0 | the beep: nearly a sine, which ends by itself in 0.2 to 0.3 s |

### Where they come from

All but the beep and the cabasa are [Freedoom's](https://github.com/freedoom/freedoom), under its BSD
license, made by ConSiGno and Sneakernets for DMXOPL. Their files and the license are in
[`third_party/freedoom-genmidi`](https://github.com/fortuna-computers/two-of-hearts/tree/master/third_party/freedoom-genmidi).
`scripts/instruments.py` makes `kernel/audio/instruments.c` from them (5 KB); after a change, run it and
commit the table, since the build doesn't. It raises all by an octave, because Doom's player, for which they
were made, counts octaves differently, and leaves out left and right. Ours are in `our-instruments.c`.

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

### synth_leave

```c fragment
void synth_leave(Synth *synth, const void *owner);
```

Lets go all notes of an owner that is gone. They fade without an owner, so a new one at the same address
doesn't reach them. Those that would sound forever, with a release of 0, are stopped.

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

## midi.h

```c fragment
Midi midi;

midi_init(&midi);
midi_take(&midi, synth, "\x90\x3c\x50", 3);
midi_end(&midi, synth);
```

A `Midi` is what one stream has: its channels, the unfinished message and the program's own instruments.
Like the synthesizer, it has no lock: the same thread uses both. The address of the `Midi` is the owner of
its notes, so it can't move until `midi_end`.

### midi_init

```c fragment
void midi_init(Midi *midi);
```

Everything as at first. Takes no memory.

### midi_take

```c fragment
void midi_take(Midi *midi, Synth *synth, const void *bytes, size_t size);
```

Plays these [bytes](#midi-messages). What they start counts from the next samples of the synthesizer. Only a
program's own instrument takes memory, 40 bytes or less.

### midi_end

```c fragment
void midi_end(Midi *midi, Synth *synth);
```

Lets all the notes go, those that the pedal holds too, and frees the memory. The notes go on fading in the
synthesizer without the `Midi` ([`synth_leave`](#synth_leave)). After it, only `midi_init`.

## instrument.h

For the kernel and programs: `Instrument` and `Half`, the 27 bytes of an instrument, with the names of their
bits (`WAVE_...`, `INSTRUMENT_DOUBLE`, `INSTRUMENT_FIXED`, `TUNE_NONE`), and the message that hands one over.
It needs no C library.

### instrument_to_midi

```c fragment
void instrument_to_midi(uint8_t kind, uint8_t number,
                        const Instrument *instrument,
                        uint8_t to[MIDI_INSTRUMENT_SIZE]);
```

Writes [the message](#a-programs-own-instrument) that hands over an instrument, for the program to write to
`/dev/audio/midi` or into a `.mid` file. `kind`: `MIDI_INSTRUMENT` or `MIDI_DRUM`. It checks nothing.

## beep.h

A library for programs, `library/beep.h`.

### beep

```c fragment
Error beep(void);
```

A short beep, instrument 0 of [our bank](#our-bank), mixed with what else plays. It never waits, and the beep
goes on after the program ends. Most programs can ignore the error: `ERROR_TOO_MANY_OPEN` when 8 streams of
notes are open, and the others of [opening `/dev/audio/midi`](#devaudiomidi).

## Inside

The thread `audio` is created at the first open or note, with the module's memory, and both stay. While something
plays, it makes one piece for each that the driver ends, and it alone calls the driver, except to read
`rate` and `channels`. Before a piece it sends the volume, if that changed. The events of the driver, maybe
in an interrupt, only count and wake it; only the one of the volume, from a thread, changes the settings.

A stream's `write` copies into the stream's ring, and the thread converts from there, so a write never waits
for the arithmetic. The same for MIDI: a write only puts the bytes in the stream's queue. The thread takes
them before each piece, so it alone touches the synthesizer, without a lock.

| File | |
|---|---|
| `audio.c` | `/dev/audio`, the thread, and the driver |
| `samples.c` | the streams of `data`: their rings, and the conversion |
| `notes.c` | the streams of `midi`: their queues, the synthesizer, and the notes of the actions |
| `settings.c` | the volume and mute, and `/dev/audio/settings` |
| `wav.c` | the header, byte by byte |
| `mixer.c` | the sum, turned down if needed |

`audio_lock` covers what they share; the thread takes it for one stream at a time.

In the synthesizer, all the arithmetic is with integers. `synth-tables.c` has the quarter of a sine, as quietness, and the powers
of two that turn quietness into a number to multiply by. From them `synth_init` makes a period of 1024 points
of each wave.

Envelopes, tremolo and vibrato move once in 8 samples, all at the same time. A note begins, and any change
counts, from the next 8 on.

On the Nano `synth.c` is compiled for speed (`-O2`, in `platform/nano/kernel.cmake`), unlike the rest.

## Tests

- `test/kernel/audio-samples.c` writes to `/dev/audio/data`, with a driver whose pieces end when the test says
  (`audio-driver.h`): what is heard, waiting, many streams, and a driver that leaves or fails.
  `audio-wav.c` and `audio-mixer.c` test those two alone.
- `test/kernel/audio-notes.c` does the same for `/dev/audio/midi` and the actions. Only in the emulator, for
  lack of room on the board.
- `test/kernel/audio-programs.c` starts a program that calls `beep()` and hands over its own instrument
  (`test/programs/use-sound.c`), with the same driver. Only in the emulator.
- `test/kernel/audio-settings.c` changes the settings, with that driver and a card in memory, and looks at what
  the driver and the card get. `test/pc/restart.c` checks the volume after a restart.
- `test/pc/audio.c` runs the whole kernel, and looks for what was written in the emulator's sound file. It
  also leaves `build/audio-demo.wav`, for the ear: scales on six instruments, drums, the beep and a chord of
  16 notes.
- `test/kernel/audio-synth.c` measures the sound: pitch, waves, envelopes, loudness and voices. Only in the
  emulator: it is too large, and too slow, for the board.
- `test/kernel/audio-same.c` compares a checksum of the samples of 500 random notes, on both, so the board
  gives the same sound as the emulator. After a change of the sound, it prints the new checksum.
- `test/kernel/audio-midi.c` checks each message by the sound it makes, and plays every instrument and drum.
  Only in the emulator, too: the board has no room for it, and gives a test 30 s.
- `test/nano/audio-speed.c` measures the time of 5 ms of sound with all the voices, while the drivers run.
  The average must be under 1,000 µs, or 1,250 if there is only noise. A chord of 16 double instruments of
  MIDI takes 873 µs. With 4 streams of samples at 44,100 stereo it must be under 250 µs, and takes 245. Both
  together, the 16 notes and the 4 streams, must be under 1,250 µs, a quarter of a core, and take 1,205; with
  AdLib's waves and everything on, 1,220. It also plays both for 5 s while the card is read, without a gap.

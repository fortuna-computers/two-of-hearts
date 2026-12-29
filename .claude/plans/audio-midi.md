# Instruments and MIDI (7.14b)

Goal: `kernel/audio/midi.c`, which turns the bytes of a MIDI stream into notes of the synthesizer, and the ready-made instruments. After 7.14a. No device yet.

Decisions: `modules/kernel/audio.md` "The instruments are Freedoom's", "The bytes of an instrument", "The plan of `audio`".

## The instruments

- From https://github.com/freedoom/freedoom, `lumps/genmidi` (BSD, `COPYING.md`; the instruments are commit 8c0a4bc of 2023-06-24). Copy to `third_party/freedoom-genmidi/`: `COPYING.md`, `config.py`, the `.sbi` files that it uses, the four modules it needs (`instrument.py`, `sbi_file.py`, `a2i_file.py`, `midi.py`), and a `README.md` of ours: where from, which commit, who made them (DMXOPL, by ConSiGno / Sneakernets, given to Freedoom with permission), what we change.
- `scripts/instruments.py` reads them and writes `kernel/audio/instruments.c`: `const Instrument`, 128 instruments and the drums 35 to 81. Committed, with a comment that says how to make it again. No new dependency.
- Config: `off1`, `off2` are the halves' `offset`; `tune` + 128 is `tune`; `note` makes it fixed. The upper 4 bits of `feedback_fm` are the sides (left, right): cleared.
- **Check the octave.** Doom's player and MIDI may count octaves differently. Measure notes 60 and 69 of the piano, organ, flute, trumpet and violin: 440 Hz (or a clean multiple that the instrument has by design) for 69. If all are off by the same octaves, the script corrects `offset`, and says so.
- Ours, in `kernel/audio/own-instruments.c`: the cabasa (drum 69: noise, very short), and bank 1, whose instrument 0 is the beep: near a sine, at once, fades by itself in about 150 ms. An instrument that bank 1 doesn't have plays as the beep.

## The MIDI stream (`midi.h`)

A `Midi`: 16 channels, what is left of an unfinished message, the program's own instruments. `midi_init`, `midi_take(midi, synth, bytes, size)`, `midi_end`. Any cut of the bytes gives the same result. Memory is taken only for an own instrument; without memory it is ignored, with a line in the log.

| Message | |
|---|---|
| `9n key velocity` | a note; velocity 0 lets it go |
| `8n key velocity` | lets it go. All with this key on this channel |
| `Cn program` | the instrument of the next notes |
| `En low high` | bend, 2 semitones each way at first |
| `Bn 0` | bank: 1 is ours, anything else MIDI's. Counts from the next `Cn` |
| `Bn 7`, `Bn 11` | volume (100 at first) and expression (127), also of notes that sound |
| `Bn 64` | pedal: from 64 on, notes that are let go sound until it is lifted |
| `Bn 101, 100, 6` | with 0, 0: how many semitones a bend is, 0 to 24 |
| `Bn 120` | silence at once |
| `Bn 121` | bend, expression and pedal as at first |
| `Bn 123` to `127` | lets all go |
| `F0 7E id 09 01 F7` | everything as at first |
| `F0 7D 32 48 ...` | an own instrument, below |

- Anything else is skipped whole: `An`, `Dn`, other `Bn`, `F1` to `F6`, other `F0 ... F7` of any length. `F8` to `FF` may come in the middle of a message and change nothing.
- A message may leave out its first byte if it is that of the one before (only `8n` to `En`; `F0` to `F7` forget it). A data byte with nothing before it is skipped. A first byte in the middle of a message drops the unfinished one.
- Channel 10 (n = 9) has the drums: the key says which. One that doesn't exist is silent. Drums ignore bends and `Cn`. Letting go does what the instrument says.
- **Loudness**: each of velocity, volume and expression takes away 40 x log10(127 / value) dB; 0 is silent. From a table.
- `midi_end`: lets everything go, the pedal too. What fades goes on in the synthesizer without its `Midi`.

## A program's own instrument

`F0 7D 32 48 KIND NUMBER`, 54 bytes, `F7`: 61 in all. `32 48` is "2H". KIND 1: instrument 0 to 127; 2: the drum of that key. Then the 27 bytes of `Instrument`, each as its high half and then its low half, 0 to 15.

- It takes the place of MIDI's bank, on all 16 channels, for the notes from then on, in this stream only. Again: replaces it.
- Another length or kind, or a half byte over 15: ignored. A wave over 8 or an unknown bit of `kind`: ignored too, so that they can get a meaning later. A fixed note over 127: ignored.

`instrument_to_midi(kind, number, const Instrument *, uint8_t to[61])` goes in `midi.c` for the tests; 10.1 gives programs one.

## Tests

`test/kernel/audio-midi.c`, both platforms. Notes are checked in the synthesizer (how many, pitch, level), sound where it matters:

- Each row of the table; the message without its first byte; `F8` inside a note and inside `F0`; a `.mid`'s usual start (Roland's and Yamaha's `F0`).
- The same 2 KB of messages whole, byte by byte, and in random pieces: the same samples.
- Pedal: let go under it, the same key again under it, lifted, `Bn 123` under it, `midi_end` under it.
- Own instruments: used, replaced, a drum, another `Midi` not touched, each wrong form, no memory, the end while one sounds.
- 1 MB of random bytes: no crash, and a note after a reset sounds. `make test-memory` too.
- Every instrument and drum at keys 36, 60, 84: some sound, within the range, and silent within 30 s of being let go. The octave check above. The beep ends by itself in 100 to 300 ms.

`test/nano/audio-speed.c`: a chord of 16 double notes of real instruments.

`make test-all`. The kernel's program on the Nano has 2 MB: say how much the table took.

## Documents

`doc/internals/audio.md`: the messages, the own instrument with an example, the lists of both banks and the drums, how to make the table again; the credit. The Code map.

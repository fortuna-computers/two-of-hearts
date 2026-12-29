# `/dev/audio/midi` (7.14d)

Goal: whoever writes MIDI to `/dev/audio/midi` is heard, mixed with the samples. After 7.14b and 7.14c.

Decisions: `modules/kernel/audio.md`.

## Steps

`kernel/audio/notes.h`, `notes.c`: the streams of `midi`.

- `open` as in `data`: only with `OPEN_WRITE`, each open its own `Midi` and queue, at most `AUDIO_MIDI_STREAMS` (8; 2 in `test/small`), `ERROR_TOO_MANY_OPEN`.
- **`write`** puts bytes in the stream's queue, 1 KB (`AUDIO_MIDI_QUEUE_SIZE`), and wakes the thread. Full: `ERROR_NOTHING_NOW`, and `resolver_ready` when there is room. No byte is ever an error.
- **The thread** empties all queues before each piece, with `midi_take`, then adds the synthesizer's samples to the mix. So only it touches the synthesizer, without a lock, and a write never waits for a piece. A note starts at the next piece: up to 5 ms, and the 30 ms that the driver holds.
- A 5 KB own-instrument set is more than the queue: the writer waits a few pieces. Fine.
- **`close`**: the thread takes what is in the queue, then `midi_end`, and the place is free. What fades sounds on, in the synthesizer. So "beep and end at once" works.
- Playing, for the 2 s of silence, is also any note that sounds.
- The synthesizer's memory, `AUDIO_VOICES`, comes with the rest at the first open.
- The part gets `notes` (that sound) and the actions `note INSTRUMENT KEY MS` and `drum KEY`, for the ear; `note` returns at once and lets go after MS (1 to 10,000). They have a `Midi` of their own, so they don't take a program's place. INSTRUMENT 128 is the beep.

## Tests

- `test/kernel/audio-notes.c`, `fresh`, both, with the fake driver of 7.14c: a note from write to samples; two streams with different instruments on the same channel; own instruments in one only; a message cut between two writes; a full queue; close with a note that fades and with one that holds; a beep, close at once, and it is heard; notes and samples together; the driver leaves and comes back; the most streams, one more, one after a close; the actions, with wrong arguments; threads that open, write random bytes and close, also in `make test-threads`.
- `test/nano/audio-speed.c`: everything at once, 32 voices and 4 streams: under 1,250 µs a piece. **If not, stop and ask Andre**, with the numbers (an unattended session leaves it to him). With margin left, propose larger limits to him; don't raise them.
- `test/pc/audio.c`: writes `build/audio-demo.wav` with the emulator: a scale on the piano, organ, flute, trumpet, violin and guitar, a drum rhythm, the beep, and a chord of 16 notes that must not sound crushed.

`make test-all`.

## For the ear

Send `build/audio-demo.wav` to Andre, and leave in `STATUS.md`, "By hand, for Andre": listen to it, then on the board `do audio note 0 60 500` and `do audio drum 38`. What he may want changed is one constant: how loud a voice is beside samples (7.14a). OPEN_QUESTIONS until he answers.

## Documents

`doc/internals/audio.md`: `midi`, with an example that plays a chord and one that beeps. `doc/user/kshell.md`: the two actions. The Code map; the numbers in `modules/kernel/audio.md`.

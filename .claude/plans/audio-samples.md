# `/dev/audio/data` and the mixer (7.14c)

Goal: the module `audio`: whoever writes a WAV to `/dev/audio/data` is heard, several at once. After 7.14a, only so that `doc/internals/audio.md` and the Code map exist; it doesn't use the synthesizer. It needs nothing of `process`: the tests use the kernel's calls (`kernel/stream.h`).

Decisions: `modules/kernel/audio.md`. Read `doc/internals/drivers.md` "sound.h", "Restarts" and "Borrowing", and `doc/internals/stream.md` "Writing a module with a stream".

## Files

- `kernel/audio/audio.c`: `MODULE(audio_init)`, the part `audio`, the device with its folder, the driver's events, the thread.
- `kernel/audio/mixer.h`, `mixer.c`: pure: adds up, limits, makes a piece.
- `kernel/audio/wav.h`, `wav.c`: pure: the header, byte by byte.
- `kernel/audio/samples.h`, `samples.c`: the streams of `data`: buffer, conversion, resources.

`/dev/audio` is a folder: `data` now, `midi` in 7.14d, `settings` in 7.14e.

## The thread

- Created at the first open, with all the memory of the module, and kept. So the idle kernel pays only for a few variables (`make test-small`). No memory: the open is `ERROR_NO_MEMORY`.
- `PRIORITY_HIGH`. It sleeps while nothing plays.
- `finished_event` may come in an interrupt and, on the PC, with the driver's lock held (`platform/pc/sound.c`): it only counts under an `IrqLock` and wakes the thread. All calls to the driver are made by the thread, with none of the module's locks held.
- When something plays: `sound_set_playing(true)`, fill the driver with `info.pieces` pieces, then one for each that ends. A piece stays untouched until its event, so there are as many buffers as pieces.
- After 2 s of pieces with nothing, `sound_set_playing(false)`. A stream that is open but dry counts as nothing.
- `info` with 2 channels: both get the same. Any `rate` and `piece_samples` that the driver says.
- **Without the driver** (gone, borrowed, failed, or an error of a call): the thread goes on at the pace of the clock, 5 ms a piece, and throws the pieces away; programs notice nothing. `added_event`: the volume is set, and it plays again. `ERROR_NO_ANSWER` goes through `driver_retry`, but a piece isn't tried twice. `removed_event` must return only when no call of ours can still use the device: see `device_begin`.
- `do sound tone` makes the driver's calls wait until it ends: nothing to do.
- `gap_event`: counted in the part.

## A stream of samples

- `open` needs `OPEN_WRITE`, else `ERROR_NOT_SUPPORTED`. Each open gives a new `Resource`. At most `AUDIO_SAMPLE_STREAMS` (8; 2 in `test/small`), those that still play after their close included: `ERROR_TOO_MANY_OPEN`, new, at the end of `kernel/error.h`: "too many are open". `do resolver find` opens to read, so it is refused: say so in `doc/`.
- **The header** is taken byte by byte: `RIFF`, size (ignored), `WAVE`, then parts; `fmt ` is read, others before `data` are skipped, of any length, with the padding byte of an odd one. Format 1, or 0xFFFE whose subformat is 1. 8 bits (unsigned) or 16, 1 or 2 channels, 8,000 to 48,000 samples/s.
- Not one of these, no `fmt ` before `data`, or not a WAV: the write that completes that field gives `ERROR_SOUND_FORMAT`, new: "this sound format isn't supported", as does each one after it.
- **The samples**: as many as `data` says, then the rest is taken and thrown away, always `OK`. A size too large for the file just means "until the close". Half a sample at the end is thrown away.
- **The buffer**: 200 ms in the stream's own format (`AUDIO_BUFFER_MS`), allocated when the header is complete; no memory: `ERROR_NO_MEMORY` for that write. Full: `ERROR_NOTHING_NOW`; the thread calls `resolver_ready` after it made room, without its lock. `write` with `from` NULL: room for at least one byte.
- **It begins to play** when it has 20 ms, or at the close, so that a slow start doesn't stutter. Dry: silence until it has 20 ms again.
- **The conversion** to the speaker's rate: a straight line between two samples, with a position in 1/65536; two channels become their average; 8 bits become 16. A stream that ends or runs dry goes to 0 over 1 ms, so that it doesn't click.
- `close`: what is in the buffer plays to its end, then the memory is freed. It never waits.
- `flush`: `OK` at once.

## The mixer

Adds everything up in `int32_t`. If the largest sample is over 32,767, the gain goes down at once for that piece, and then back to 1 in about 200 ms, in a line inside each piece. As Ace's `mix_block` (`../ace-of-clubs/kernel/audio/mix.c`), without its volume. The gain's change starts at the beginning of the piece, so nothing is ever cut.

## The part `audio`

Read-only: `streams` (open), `playing`, `gaps`, `busiest_us` (the slowest piece since the start), `limited` (how many pieces were turned down). Volume and mute: 7.14e.

`platform_limits.h`, all three: `AUDIO_SAMPLE_STREAMS`, `AUDIO_BUFFER_MS`, `AUDIO_STACK_SIZE` (4 KB; measure it).

## Other tests that use the driver

The OS now has a module for the type "sound", and a second one for the same type is a kernel crash. Check who registers one after `modules_init`: `test/pc/sound.c:420`, `test/nano/sound.c:556`, `test/kernel/devices-other.c:80`, `test/kernel/borrow.c`. Those in the test build that need the driver for themselves use `devices_borrow`.

## Tests

- `test/kernel/audio-wav.c`, both: good headers (8 and 16 bits, 1 and 2 channels, extra parts, odd ones, 0xFFFE), whole and byte by byte; each wrong field; cut anywhere; random bytes.
- `test/kernel/audio-mixer.c`, both: the sum; the limit with 4 full streams, never over the range and no jump; the way back.
- `test/kernel/audio-samples.c`, `fresh`, both, with a fake driver whose pieces end when the test says:
  - a ramp at 48,000 comes out exact; a 1 kHz sine from 8,000, 11,025, 22,050 and 44,100 keeps its pitch and level; stereo; 8 bits;
  - 200 ms fit and the next write waits, `limit_ms` 0 and `stream_wait` included, and goes on when a piece ends;
  - close with a full buffer: all of it is heard; samples after `data`'s size aren't; dry and back;
  - the most streams, one more, and one after a close;
  - two formats at once; the amplifier on and off after 2 s (count pieces, not time);
  - the driver leaves in the middle, `devices_borrow` and back, a driver that never comes, one that fails: writers go on at the right pace; the volume is set again;
  - threads: 4 that open, write and close while the driver restarts, 1,000 rounds; also in `make test-threads`.
- `test/pc/audio.c`: the whole kernel with `--sound-file`: the file has what was written.
- `test/nano/audio-speed.c`: 4 streams at 44,100 stereo: under 250 µs a piece; and no gap in 10 s with the card being read.

`make test-all`.

## Documents

`doc/internals/audio.md`: `data`, with an example that writes a file and one that writes "until the close"; the mixer; the part's values. `stream.md`, `resolver.md`: the devices that exist. `drivers.md`: the errors' table. The Code map, and the measured numbers in `modules/kernel/audio.md`.

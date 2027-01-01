# soundfiles: sound files

`soundfiles.1` is the library that reads sound files. It only reads: playing is the program's, by writing what it gives.
It is in `/rom/lib`, and its code is in `library/soundfiles/`. Most programs want only
[`audiofile.h`](#audiofileh), which opens any file of samples without knowing its format. It reads:

- WAV, through [`wavfile.h`](#wavfileh): samples, for [`/dev/audio/data`](../internals/audio.md#devaudiodata).
- MP3, through [`mp3.h`](#mp3h): samples too.
- MOD (ProTracker modules), through [`mod.h`](#modh): samples too.
- XM (FastTracker 2 modules), through [`xmfile.h`](#xmfileh): samples too.
- MIDI (`.mid`), through [`midifile.h`](#midifileh): notes, for
  [`/dev/audio/midi`](../internals/audio.md#devaudiomidi).

- [Using it](#using-it)
- [What holds for all formats](#what-holds-for-all-formats)
- [A whole program](#a-whole-program)
- [audiofile.h](#audiofileh)
- [wavfile.h](#wavfileh)
- [midifile.h](#midifileh)
- [mp3.h](#mp3h)
- [mod.h](#modh)
- [xmfile.h](#xmfileh)

## Using it

Include the header that you use, and name the library, and [`res2h`](res2h.md), which it needs, in the `Makefile`:

```
LIBRARIES_try-play := soundfiles.1 res2h.1
```

More on [building a program](README.md#building-it).

## What holds for all formats

- **A file or a block of memory.** Both give the same. A block of memory isn't copied: it must stay until the
  close, but for an [XM](#xmfileh), which is no longer needed once it is open.
- **Full paths only**, as in `res2h`, such as `/sd/song.wav`.
- **Samples are of 16 bits, with a sign**, in all but MIDI, which has none. A *frame* has one sample for each channel,
  the left one first, so a read of `frames` frames needs room for `frames * channels` samples.
- **The end** is `ERROR_STREAM_END`, as in a stream: a read of samples with some frames left gives those,
  with `OK`, and the next one the error. So a player is a loop `while (... == OK)`.
- **Errors** are returned as an `Error`, and `res2h_error_text` gives their text. A file that isn't sound, or is of a
  kind that isn't read, is `ERROR_SOUND_FORMAT`. The others are those of opening and reading a file, such as
  `ERROR_FILE_NOT_FOUND`, and `ERROR_NO_MEMORY`.
- **A read of samples that fails halfway** gives what came before, with `OK`, and the error comes with the next read.
  After that, the reader goes on from where it was.
- **Several files can be open at once**, but only one [MOD](#modh), also through `audiofile.h`. One of them is used by one thread at a
  time.

## A whole program

It plays the WAV, MP3, MOD or XM file whose path is its argument:

```c
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles/audiofile.h"

#define FRAMES 1024

int main(int argc, char **argv)
{
    static int16_t samples[FRAMES * 2]; /* room for two channels */
    /* The header of a WAV of 16 bits, with the largest size: "until the close". */
    uint8_t header[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\0\0\0\0\0\0\0\0\0\0\0\0\x10\0data\xff\xff\xff\xff";
    AudioFile *song;
    AudioInfo info;
    Stream *sound;
    size_t got;

    if (argc < 2 || af_open(argv[1], &song, &info) != OK)
        return 1;
    if (res2h_stream_open("/dev/audio/data", OPEN_WRITE, &sound, 0) != OK)
        return 2;

    /* The channels, the rate and the bytes of a frame. Both processors are little-endian, as a WAV. */
    header[22] = (uint8_t)info.channels;
    memcpy(header + 24, &info.rate, 4);
    header[32] = (uint8_t)(info.channels * 2);
    res2h_stream_write(sound, header, sizeof header - 1, NULL, FOREVER);

    Error e;
    while ((e = af_read(song, samples, FRAMES, &got)) == OK)
        if (res2h_stream_write(sound, samples, got * (size_t)info.channels * 2, NULL, FOREVER) != OK)
            break;

    res2h_stream_close(sound); /* what was written plays to its end */
    af_close(song);
    return e == ERROR_STREAM_END ? 0 : 3;
}
```

## audiofile.h

It reads a WAV, MP3, MOD or XM file through one interface, and is above the readers of those formats, whose sections
below say what each reads and what it costs.

```c fragment
typedef struct AudioFile AudioFile;

typedef enum { AUDIOFILE_WAV, AUDIOFILE_MP3, AUDIOFILE_MOD, AUDIOFILE_XM } AudioFileType;

typedef struct {
    AudioFileType type;
    uint32_t rate;
    int channels;        /* 1 or 2: what af_read gives */
    uint32_t frames;
    bool exact;          /* MP3: may be false; XM: always false, within about 1 ms */
    int file_bits;       /* WAV, otherwise 0 */
    bool file_float;
    int file_channels;   /* WAV and MP3, otherwise 0 */
    int kbps;            /* MP3, otherwise 0 */
    int module_channels; /* MOD and XM, otherwise 0 */
} AudioInfo;
```

- `Error af_open(const char *path, AudioFile **file, AudioInfo *info)`: finds the format and opens the file. `info`
  can be NULL. After an error, `*file` is NULL.
- `Error af_open_memory(const void *from, size_t size, AudioFile **file, AudioInfo *info)`: the same for a file in
  memory. NULL for `from` is `ERROR_BAD_REQUEST`. Keep the memory until the close: only an XM doesn't need it.
- `Error af_read(AudioFile *file, int16_t *to, size_t frames, size_t *got)`: up to `frames` frames into `to`, and in
  `got` how many. With none left: `ERROR_STREAM_END`.
- `Error af_seek(AudioFile *file, uint32_t frame)`: the next read begins at `frame`. How near it gets is the format's:
  exact in a WAV, [about 50 ms](#length-and-seek) in an MP3, the [tick](#length-and-seek-of-a-module) at or before in
  a MOD, and [about 1 ms](#length-and-seek-of-an-xm) in an XM.
- `uint32_t af_tell(const AudioFile *file)`: the frame that the next read begins at.
- `void af_close(AudioFile *file)`: closes the file and frees the reader. NULL does nothing.

**The format is found by the first bytes**, never by the name: a WAV, an XM, a MOD or an MP3, asked in this order. An
MP3 is known by an ID3 tag or by the 11 bits that start a frame, so one with other junk before its first frame is
refused here, though [`mp3.h`](#mp3h) reads it. Anything else is `ERROR_SOUND_FORMAT`, a `.mid` too, which has no
samples: a program that wants both tries [`midifile_open`](#midifileh) after that error, and not before, since it loads the
whole file and refuses one over 4 MB. [`play`](../user/play.md) (`programs/play/`) does that. The other errors are those of the
format's reader, such as `ERROR_IN_USE` for a second MOD.

Since the file may be an MP3, a thread that calls these functions needs [32 KB of stack](#what-it-costs).

## wavfile.h

```c fragment
typedef struct WavFile WavFile;

typedef struct {
    uint32_t rate;       /* 8000 to 48000 */
    int channels;        /* 1 or 2: what wavfile_read gives */
    uint32_t frames;
    int file_bits;       /* 8, 16, 24 or 32 */
    bool file_float;
    int file_channels;
} WavInfo;
```

- `Error wavfile_open(const char *path, WavFile **file, WavInfo *info)`: opens a file and reads its headers. `info` can
  be NULL. After an error, `*file` is NULL.
- `Error wavfile_open_memory(const void *from, size_t size, WavFile **file, WavInfo *info)`: the same for a WAV in
  memory. NULL for `from` is `ERROR_BAD_REQUEST`.
- `Error wavfile_read(WavFile *file, int16_t *to, size_t frames, size_t *got)`: up to `frames` frames into `to`, and in
  `got` how many. It gives fewer than asked at the end of the samples, and with an error of the file. With none left:
  `ERROR_STREAM_END`, and `got` is 0. Asking for 0 frames is `OK`.
- `Error wavfile_seek(WavFile *file, uint32_t frame)`: the next read begins at `frame`; past the end is the end. It
  always returns `OK`: the file is only moved by the next read.
- `uint32_t wavfile_tell(const WavFile *file)`: the frame that the next read begins at.
- `void wavfile_close(WavFile *file)`: closes the file and frees the reader. NULL does nothing.

Each open file takes about 4 KB of memory, and is read in pieces of up to 4 KB.

### What it reads

Samples without compression (PCM) of 8, 16, 24 or 32 bits, samples of `float` of 32 bits, and the "extensible" header
with one of these. From 8,000 to 48,000 frames a second. `/dev/audio/data` itself plays only 8 and 16 bits, so a file
of 24 or 32 bits is played through this library, as above.

| In the file | What is given |
|---|---|
| 8 bits | `(x - 128) * 256` |
| 16 bits | as it is |
| 24 and 32 bits | the upper 16 bits |
| `float` | limited to -1 to 1, times 32767, cut towards zero; what isn't a number is 0 |

Of a file with more than two channels it gives the first two; `file_channels` says how many there are.

- **Parts that it doesn't know** are skipped, and so is what comes after `data`.
- **A size of `data`** that is 0, the largest one, or more than the file has means "to the end of the file".
- **Half a frame** at the end is left out.
- **A file that got shorter** while it was open ends there.

`ERROR_SOUND_FORMAT`: not a WAV; no `fmt ` or `data` part, or `data` before `fmt `; a header that is cut short; no
channels, or a size of frame that doesn't match them; another encoding, such as ADPCM or 12 bits; another rate; or a
frame of more than 4 KB.

## midifile.h

A `.mid` has no samples: it has MIDI messages, such as "start this note", each with its time. The reader gives them one
by one; the program waits for the time of each, and writes it as it is to
[`/dev/audio/midi`](../internals/audio.md#devaudiomidi).

```c fragment
typedef struct MidiFile MidiFile;

typedef struct {
    int tracks;
    uint32_t length_ms; /* to the last end of a track */
} MidiFileInfo;

typedef struct {
    uint32_t when_ms;     /* from the start of the song */
    const uint8_t *bytes; /* whole, with its first byte */
    size_t size;
} MidiMessage;
```

- `Error midifile_open(const char *path, MidiFile **file, MidiFileInfo *info)`: loads the file whole, up to 4 MB, and
  closes it. Over that: `ERROR_FILE_TOO_BIG`. On the Nano the last few KB before 4 MB are `ERROR_NO_MEMORY`, since
  [`malloc`](../internals/c-library.md#memory) has no piece that large. `info` can be NULL, which is faster, since the
  length is found by going through the song. After an error, `*file` is NULL.
- `Error midifile_open_memory(const void *from, size_t size, MidiFile **file, MidiFileInfo *info)`: the same for a file
  in memory, of any size. NULL for `from` is `ERROR_BAD_REQUEST`.
- `Error midifile_next(MidiFile *file, MidiMessage *message)`: the next message of all the tracks together. `bytes` is
  good until the next call with this `file`. With none left: `ERROR_STREAM_END`.
- `Error midifile_seek(MidiFile *file, uint32_t ms)`: [the jump](#the-jump).
- `void midifile_close(MidiFile *file)`: frees all. NULL does nothing.

### Playing one

It plays the file whose path is its argument. Each wait is counted from the start of the song, and not from the message
before: otherwise the small delays would add up.

```c
#include "res2h/res2h.h"
#include "soundfiles/midifile.h"

/* Microseconds since the computer started. */
static int64_t now(Database *clock)
{
    int64_t us = 0;

    res2h_db_get_int(clock, "uptime", &us);
    return us;
}

int main(int argc, char **argv)
{
    MidiFile *song;
    MidiMessage message;
    Database *clock;
    Stream *notes;
    Error e;

    if (argc < 2 || midifile_open(argv[1], &song, NULL) != OK)
        return 1;
    if (res2h_db_open("/dev/clock", OPEN_READ, &clock, NULL, 0) != OK)
        return 2;
    if (res2h_stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0) != OK)
        return 3;

    int64_t start = now(clock);

    while ((e = midifile_next(song, &message)) == OK) {
        int64_t due = start + message.when_ms * INT64_C(1000), at = now(clock);

        if (due > at)
            res2h_wait(NULL, 0, (uint32_t)((due - at) / 1000)); /* only a sleep */
        if (res2h_stream_write(notes, message.bytes, message.size, NULL, FOREVER) != OK)
            break;
    }
    res2h_stream_close(notes); /* lets go the notes that still sound */
    res2h_db_close(clock);
    midifile_close(song);
    return e == ERROR_STREAM_END ? 0 : 4;
}
```

### The jump

`midifile_seek` goes to the time `ms`. So that the music sounds there as if it had played until then, the next calls of
`midifile_next` first give what was set before, all with `ms` as their time:

1. The messages from `F0` to `F7`, in their order, since they may be
   [instruments of the file's own](../internals/audio.md#a-programs-own-instrument). One that resets everything
   (`F0 7E id 09 01 F7`) is given too, but nothing from before it.
2. For each channel, what was set of: bank, instrument, volume, expression, pedal, how far a bend goes, and the bend.

Then come the messages from `ms` on. Past the end there are none, and a jump to 0 gives only what is at 0.

- **The notes that sound** are the program's to silence, before it goes on: `Bn 120 0` on each channel. To go back, the
  better message is the reset, `F0 7E 7F 09 01 F7`: it silences too, and undoes what the song sets only after `ms`,
  which the jump doesn't know.
- **The notes that began before `ms`** aren't given, only their ends, which do nothing.
- **The player's clock** moves too: in the program above, `start` becomes the time of the jump less `ms`.
- **`ERROR_NO_MEMORY`**: there was no room for the list of the messages from `F0`. The file is then as if just opened.

### What it reads

Files of kind 0 (one track) and 1 (several, played together), up to 65,535 tracks.

- **All the messages from `8n` to `En`** are given, with their first byte also where the file leaves it out. What the
  synthesizer does with them: [MIDI messages](../internals/audio.md#midi-messages).
- **Messages from `F0` to `F7`** are given up to 256 bytes. Longer ones, and those that the file has in pieces, are
  skipped. So are texts and all else that isn't to be played.
- **Changes of tempo** count for all the tracks, and are already in `when_ms`.
- **At the same time**, the messages of the first track come first.
- **A track that is cut short or wrong** ends there, and the others go on.
- **Times over 49 days** stay at the largest number.

`ERROR_SOUND_FORMAT`: not a MIDI file; kind 2, which has several songs; time counted in the frames of a film; or no
tracks.

## mp3.h

```c fragment
typedef struct Mp3File Mp3File;

typedef struct {
    uint32_t rate;   /* 8000 to 48000 */
    int channels;    /* 1 or 2 */
    uint32_t frames; /* only an estimate if `exact` is false */
    int kbps;        /* the average; of the first frame if the file doesn't say */
    bool vbr, exact;
} Mp3Info;
```

- `Error mp3_open(const char *path, Mp3File **file, Mp3Info *info)`: opens a file and finds its first frame. `info`
  can be NULL. After an error, `*file` is NULL.
- `Error mp3_open_memory(const void *from, size_t size, Mp3File **file, Mp3Info *info)`: the same for an MP3 in memory.
  NULL for `from` is `ERROR_BAD_REQUEST`.
- `Error mp3_read(Mp3File *file, int16_t *to, size_t frames, size_t *got)`: as `wavfile_read`: up to `frames` frames
  into `to`, and `ERROR_STREAM_END` with none left.
- `Error mp3_seek(Mp3File *file, uint32_t frame)`: the next read begins at about `frame` (see
  [Length and seek](#length-and-seek)); past `frames` is `frames`. It reads the file, so it can return an error of it:
  the next read then goes on from the new place.
- `uint32_t mp3_tell(const Mp3File *file)`: the frame that the next read begins at, counted from the last seek.
- `void mp3_close(Mp3File *file)`: closes the file and frees the reader. NULL does nothing.

The decoder is [minimp3](https://github.com/lieff/minimp3) (lieff, CC0), unchanged, in `third_party/minimp3/`.

### What it costs

- **Stack:** decoding takes about 18 KB. A program's main thread has 64 KB; a thread started to read an MP3 needs at
  least 32 KB. On the Nano, a program that only opened and read one had used 21 KB in all.
- **Memory:** about 28 KB for each open file. The file is read in pieces of up to 16 KB, never whole.
- **Time**, on the Nano (2027-01-01, music of 44,100 Hz stereo, read from `/tmp`): 5% of one core; 4 ms to open; and
  1.7 ms for the slowest read of 1,024 frames, which play for 23 ms.

### What it reads

MPEG-1, MPEG-2 and MPEG-2.5 layer III (8,000 to 48,000 Hz), mono, stereo and joint stereo. Layers I and II aren't
read. The rate and the channels are those of the first frame; a later frame with another number of channels is
skipped.

- **Tags:** an ID3v2 tag at the start, and an ID3v1 or APEv2 tag at the end, are skipped. Their text isn't read.
- **Junk:** bytes that aren't a frame are skipped. A file cut in the middle of a frame gives its whole frames and ends
  without an error.
- **Silence:** what the encoder added at the start and the end isn't removed, so a song has some tens of
  milliseconds of silence at each end.

`ERROR_SOUND_FORMAT`: no frame of layer III in the first 64 KB after the tags.

### Length and seek

With a Xing or `Info` header in the first frame (most encoders write one), `frames` is the header's number of MP3
frames times their size (1,152 frames in MPEG-1, 576 in MPEG-2 and 2.5), and `exact` is true. The frame with the header
has no sound and isn't given. Without one, `frames` is estimated from the size of the file and the first frame's
bitrate, which is right if the bitrate doesn't change; `exact` is false. `kbps` is the average from the header's number
of bytes, when it has one.

A read may give a little more than `frames`, so read until `ERROR_STREAM_END`. A file that was cut gives fewer.

`mp3_seek` uses the header's table when it has one, and a proportion of the file otherwise. A frame of an MP3 needs the
ones before it, so a seek starts three frames early and drops what can't be decoded: the place is right to within a
couple of MP3 frames (about 50 ms). A seek to 0 is exact.

## mod.h

A module (MOD) is a song made of short recorded sounds and the notes that play them, as the Amiga's trackers wrote.
The library plays it into samples.

```c fragment
typedef struct ModFile ModFile;

typedef struct {
    uint32_t rate;    /* always 44100 */
    int channels;     /* always 2: what mod_read gives */
    uint32_t frames;  /* exact; once through, without the loop */
    int mod_channels; /* the module's own, 1 to 16 */
    char title[21];   /* the song's name, trailing spaces cut */
} ModInfo;
```

- `Error mod_open(const char *path, ModFile **file, ModInfo *info)`: opens a module and loads it whole. `info` can be
  NULL. After an error, `*file` is NULL.
- `Error mod_open_memory(const void *from, size_t size, ModFile **file, ModInfo *info)`: the same for a module in
  memory. NULL for `from` is `ERROR_BAD_REQUEST`.
- `Error mod_read(ModFile *file, int16_t *to, size_t frames, size_t *got)`: as `wavfile_read`: up to `frames` frames
  into `to`, and `ERROR_STREAM_END` at the end of the song.
- `Error mod_seek(ModFile *file, uint32_t frame)`: the next read begins at the start of the tick at or before `frame`
  (see [Length and seek](#length-and-seek-of-a-module)); past `frames` is `frames`.
- `uint32_t mod_tell(const ModFile *file)`: the frame that the next read begins at.
- `void mod_close(ModFile *file)`: frees the reader. NULL does nothing.

The player is [micromod](https://github.com/martincameron/micromod) (copyright 2019, Martin Cameron, BSD-3),
unchanged, in `third_party/micromod/`, with its license.

### What a module costs

- **One open at a time** in each program, since micromod keeps what it plays in the program's global variables. A
  second one is `ERROR_IN_USE`, until the first is closed.
- **Memory:** the whole module, which is usually tens or hundreds of KB. Over 4 MB it is refused.
- **Time**, on the Nano (2027-01-01, a module of 4 channels, read from `/tmp`): under 1% of one core; 4 ms to open;
  and 0.3 ms for the slowest read of 1,024 frames, which play for 23 ms.

### Which modules it reads

Those with 1 to 16 channels and a signature at the byte 1,080: `M.K.`, `M!K!`, `N.T.`, `FLT4`, `xCHN` and `xxCH`.
The old ones with 15 sounds have no signature and are refused. The output is always 44,100 Hz stereo. The Amiga puts
each channel fully left or right: the library mixes a quarter of each side into the other, which is kinder on
headphones.

A file whose last sounds are cut short, as many found online, opens, with silence there. `ERROR_SOUND_FORMAT`: not a
module, cut before the end of its patterns, shorter than it says (in memory only), or a song over an hour.
`ERROR_FILE_TOO_BIG`: a module over 4 MB.

### Length and seek of a module

`frames` is exact: the opening goes through the whole song, without making sound. The song ends where it would start
again; it doesn't loop, so to play it again, `mod_seek(file, 0)`.

A song is made of ticks, usually of 20 ms. `mod_seek` goes through the song again up to the tick, so the place is
right to one tick, and notes that began before it sound as they should. It takes longer the farther the place is.

## xmfile.h

An XM is a module too, as a MOD, by FastTracker 2 and the programs that came after it: with more channels, longer and
better sounds, and instruments whose volume and place change while a note sounds.

```c fragment
typedef struct XmFile XmFile;

typedef struct {
    uint32_t rate;   /* always 44100 */
    int channels;    /* always 2: what xmf_read gives */
    uint32_t frames; /* within about 1 ms; once through, without the loop */
    int xm_channels; /* the module's own: 1 to 32, and up to 255 from newer programs */
    char title[21];  /* the song's name, trailing spaces cut */
} XmInfo;
```

- `Error xmf_open(const char *path, XmFile **file, XmInfo *info)`: loads a module and closes its file. `info` can be
  NULL. After an error, `*file` is NULL.
- `Error xmf_open_memory(const void *from, size_t size, XmFile **file, XmInfo *info)`: the same for an XM in memory,
  which isn't needed after the return. NULL for `from` is `ERROR_BAD_REQUEST`.
- `Error xmf_read(XmFile *file, int16_t *to, size_t frames, size_t *got)`: as `wavfile_read`: up to `frames` frames
  into `to`, and `ERROR_STREAM_END` at the end of the song.
- `Error xmf_seek(XmFile *file, uint32_t frame)`: the next read begins at `frame` (see
  [Length and seek](#length-and-seek-of-an-xm)); past `frames` is `frames`. It always returns `OK`.
- `uint32_t xmf_tell(const XmFile *file)`: the frame that the next read begins at.
- `void xmf_close(XmFile *file)`: frees the reader. NULL does nothing.

The player is [libxm](https://github.com/Artefact2/libxm) (Romain "Artefact2" Dalmaso, WTFPL), unchanged, in
`third_party/libxm/`, with its license. It calculates with `float`, and goes smoothly from one sample to the next and
from one note to the next. What is louder than the largest sample is cut there.

### What an XM costs

- **Memory:** about the size of its sounds as 16 bits, and the patterns. While it opens, also the file and 64 KB. Over
  8 MB a file is refused, but on the Nano one of about 4 MB is already `ERROR_NO_MEMORY`, since
  [`malloc`](../internals/c-library.md#memory) has no piece that large.
- **Time**, on the Nano (2027-01-01, a module of 8 channels, read from `/tmp`): 13% of one core; and 3.4 ms for the
  slowest read of 1,024 frames, which play for 23 ms. It grows with the channels that sound at once.
- **Opening** takes longer than for the other formats, since it goes through the whole song: 0.4 s for that one, which
  plays for 213 s.

### Which XMs it reads

Version 1.04, which is what nearly all programs write. The output is always 44,100 Hz stereo.

A file that is cut short after its header opens, and what is missing is silent. So does one with small mistakes, such as
a loop outside of its sound. `ERROR_SOUND_FORMAT`: not an XM, or of another version; cut inside its header (the first 336
bytes); no channels, no places in the song, or 0 beats per minute; lengths that can't be; or a song over an hour.

### Length and seek of an XM

The opening goes through the whole song, without sound, until it comes back to a row that it has played, and that is
`frames`. The song doesn't loop: to play it again, `xmf_seek(file, 0)`.

`xmf_seek` plays the song again up to `frame`, in silence and with few samples. So it takes longer the farther the place
is. The notes after it come within about 1 ms of where they should; one that began before sounds on, but not with the same
samples as without the jump. A seek to 0 is exact.

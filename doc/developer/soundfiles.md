# soundfiles: sound files

`soundfiles.1` is the library that reads sound files, and gives a program their samples. It only reads: playing is the
program's, by writing what it reads to [`/dev/audio/data`](../internals/audio.md#devaudiodata). For now it reads only
WAV, through [`wavfile.h`](#wavfileh). It is in `/rom/lib`, and its code is in `library/soundfiles/`.

- [Using it](#using-it)
- [What holds for all formats](#what-holds-for-all-formats)
- [A whole program](#a-whole-program)
- [wavfile.h](#wavfileh)

## Using it

Include the header of the format, and name the library, and [`res2h`](res2h.md), which it needs, in the `Makefile`:

```
LIBRARIES_try-play := soundfiles.1 res2h.1
```

More on [building a program](README.md#building-it).

## What holds for all formats

- **A file or a block of memory.** Both give the same samples. A block of memory isn't copied: it must stay until the
  close.
- **Full paths only**, as in `res2h`, such as `/sd/song.wav`.
- **Samples are of 16 bits, with a sign.** A *frame* has one sample for each channel, the left one first, so a read of
  `frames` frames needs room for `frames * channels` samples.
- **The end** is `ERROR_STREAM_END`, as in a stream: a read with some frames left gives those, with `OK`, and the
  next one the error. So a player is a loop `while (... == OK)`.
- **Errors** are returned as an `Error`, and `res2h_error_text` gives their text. A file that isn't sound, or is of a
  kind that isn't read, is `ERROR_SOUND_FORMAT`. The others are those of opening and reading a file, such as
  `ERROR_FILE_NOT_FOUND`, and `ERROR_NO_MEMORY`.
- **A read that fails halfway** gives what came before, with `OK`, and the error comes with the next read. After that,
  the reader goes on from where it was.
- **Several files can be open at once.** One of them is used by one thread at a time.

## A whole program

It plays the WAV file whose path is its argument:

```c
#include <string.h>

#include "res2h/res2h.h"
#include "soundfiles/wavfile.h"

#define FRAMES 1024

int main(int argc, char **argv)
{
    static int16_t samples[FRAMES * 2]; /* room for two channels */
    /* The header of a WAV of 16 bits, with the largest size: "until the close". */
    uint8_t header[] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\0\0\0\0\0\0\0\0\0\0\0\0\x10\0data\xff\xff\xff\xff";
    WavFile *song;
    WavInfo info;
    Stream *sound;
    size_t got;

    if (argc < 2 || wavfile_open(argv[1], &song, &info) != OK)
        return 1;
    if (res2h_stream_open("/dev/audio/data", OPEN_WRITE, &sound, 0) != OK)
        return 2;

    /* The channels, the rate and the bytes of a frame. Both processors are little-endian, as a WAV. */
    header[22] = (uint8_t)info.channels;
    memcpy(header + 24, &info.rate, 4);
    header[32] = (uint8_t)(info.channels * 2);
    res2h_stream_write(sound, header, sizeof header - 1, NULL, FOREVER);

    Error e;
    while ((e = wavfile_read(song, samples, FRAMES, &got)) == OK)
        if (res2h_stream_write(sound, samples, got * (size_t)info.channels * 2, NULL, FOREVER) != OK)
            break;

    res2h_stream_close(sound); /* what was written plays to its end */
    wavfile_close(song);
    return e == ERROR_STREAM_END ? 0 : 3;
}
```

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

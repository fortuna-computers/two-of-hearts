/* See audiofile.h. From Ace of Clubs' sdk/audiofile. */
#include "audiofile.h"

#include <stdlib.h>
#include <string.h>

#include "mod-sniff.h"
#include "mod.h"
#include "mp3.h"
#include "source.h"
#include "wavfile.h"
#include "xm-sniff.h"
#include "xmfile.h"

/* ---- Which bytes start each format ---- */

static bool is_wav(const uint8_t *head, size_t size)
{
    return size >= 12 && !memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4);
}

/* An ID3 tag, or the 11 bits that start a frame. */
static bool is_mp3(const uint8_t *head, size_t size)
{
    return (size >= 3 && !memcmp(head, "ID3", 3)) || (size >= 2 && head[0] == 0xff && (head[1] & 0xe0) == 0xe0);
}

/* The readers' own, which take any pointer. */
static bool is_xm(const uint8_t *head, size_t size) { return xmf_sniff(head, size); }
static bool is_mod(const uint8_t *head, size_t size) { return mod_sniff(head, size); }

/* ---- The readers, with one form ---- */

/* Opens `path`, or with NULL the `size` bytes at `from`. Sets *file and *info only with OK. */
static Error open_wav(const char *path, const void *from, size_t size, void **file, AudioInfo *info)
{
    WavFile *wav;
    WavInfo i;
    Error e = path ? wavfile_open(path, &wav, &i) : wavfile_open_memory(from, size, &wav, &i);

    if (e != OK)
        return e;
    *file = wav;
    *info = (AudioInfo){ .type = AUDIOFILE_WAV,
                         .rate = i.rate,
                         .channels = i.channels,
                         .frames = i.frames,
                         .exact = true,
                         .file_bits = i.file_bits,
                         .file_float = i.file_float,
                         .file_channels = i.file_channels };
    return OK;
}

static Error open_mp3(const char *path, const void *from, size_t size, void **file, AudioInfo *info)
{
    Mp3File *mp3;
    Mp3Info i;
    Error e = path ? mp3_open(path, &mp3, &i) : mp3_open_memory(from, size, &mp3, &i);

    if (e != OK)
        return e;
    *file = mp3;
    *info = (AudioInfo){ .type = AUDIOFILE_MP3,
                         .rate = i.rate,
                         .channels = i.channels,
                         .frames = i.frames,
                         .exact = i.exact,
                         .file_channels = i.channels,
                         .kbps = i.kbps };
    return OK;
}

static Error open_mod(const char *path, const void *from, size_t size, void **file, AudioInfo *info)
{
    ModFile *mod;
    ModInfo i;
    Error e = path ? mod_open(path, &mod, &i) : mod_open_memory(from, size, &mod, &i);

    if (e != OK)
        return e;
    *file = mod;
    *info = (AudioInfo){ .type = AUDIOFILE_MOD,
                         .rate = i.rate,
                         .channels = i.channels,
                         .frames = i.frames,
                         .exact = true,
                         .module_channels = i.mod_channels };
    return OK;
}

static Error open_xm(const char *path, const void *from, size_t size, void **file, AudioInfo *info)
{
    XmFile *xm;
    XmInfo i;
    Error e = path ? xmf_open(path, &xm, &i) : xmf_open_memory(from, size, &xm, &i);

    if (e != OK)
        return e;
    *file = xm;
    *info = (AudioInfo){ .type = AUDIOFILE_XM,
                         .rate = i.rate,
                         .channels = i.channels,
                         .frames = i.frames,
                         .exact = false,
                         .module_channels = i.xm_channels };
    return OK;
}

/* A function must not be called through a type that isn't its own: these only turn the pointer's type. */
#define CALLS(prefix, Type)                                                              \
    static Error read_##prefix(void *file, int16_t *to, size_t frames, size_t *got)      \
    {                                                                                    \
        return prefix##_read((Type *)file, to, frames, got);                             \
    }                                                                                    \
    static Error seek_##prefix(void *file, uint32_t frame)                               \
    {                                                                                    \
        return prefix##_seek((Type *)file, frame);                                       \
    }                                                                                    \
    static uint32_t tell_##prefix(const void *file)                                      \
    {                                                                                    \
        return prefix##_tell((const Type *)file);                                        \
    }                                                                                    \
    static void close_##prefix(void *file)                                               \
    {                                                                                    \
        prefix##_close((Type *)file);                                                    \
    }

CALLS(wavfile, WavFile)
CALLS(mp3, Mp3File)
CALLS(mod, ModFile)
CALLS(xmf, XmFile)

typedef struct {
    bool (*is)(const uint8_t *head, size_t size);
    Error (*open)(const char *path, const void *from, size_t size, void **file, AudioInfo *info);
    Error (*read)(void *file, int16_t *to, size_t frames, size_t *got);
    Error (*seek)(void *file, uint32_t frame);
    uint32_t (*tell)(const void *file);
    void (*close)(void *file);
} Format;

#define FORMAT(is, open, prefix) { is, open, read_##prefix, seek_##prefix, tell_##prefix, close_##prefix }

/* Asked in this order: an MP3 is known by only 11 bits, and a MOD by 4 letters in the middle. */
static const Format formats[] = {
    FORMAT(is_wav, open_wav, wavfile),
    FORMAT(is_xm, open_xm, xmf),
    FORMAT(is_mod, open_mod, mod),
    FORMAT(is_mp3, open_mp3, mp3),
};

struct AudioFile {
    const Format *format;
    void *file; /* of the format's reader */
};

/* ---- The library's functions ---- */

/* Opens what starts with `head`, from `path`, or with NULL from memory. */
static Error open_as(const uint8_t *head, size_t head_size, const char *path, const void *from, size_t size,
                     AudioFile **file, AudioInfo *info)
{
    const Format *format = NULL;

    for (size_t i = 0; i < sizeof formats / sizeof *formats && !format; i++)
        if (formats[i].is(head, head_size))
            format = &formats[i];
    if (!format)
        return ERROR_SOUND_FORMAT;

    AudioFile *f = malloc(sizeof *f);

    if (!f)
        return ERROR_NO_MEMORY;

    AudioInfo found;
    Error e = format->open(path, from, size, &f->file, &found);

    if (e != OK) {
        free(f);
        return e;
    }
    f->format = format;
    if (info)
        *info = found;
    *file = f;
    return OK;
}

Error af_open(const char *path, AudioFile **file, AudioInfo *info)
{
    uint8_t head[MOD_HEADER_BYTES]; /* the most that a format is known by */
    Source source;
    size_t got;

    *file = NULL;

    Error e = source_open(&source, path);

    if (e != OK)
        return e;
    e = source_read(&source, 0, head, sizeof head, &got);
    source_close(&source); /* the reader opens it again */
    return e == OK ? open_as(head, got, path, NULL, 0, file, info) : e;
}

Error af_open_memory(const void *from, size_t size, AudioFile **file, AudioInfo *info)
{
    *file = NULL;
    if (!from)
        return ERROR_BAD_REQUEST;
    return open_as(from, size < MOD_HEADER_BYTES ? size : MOD_HEADER_BYTES, NULL, from, size, file, info);
}

Error af_read(AudioFile *file, int16_t *to, size_t frames, size_t *got)
{
    return file->format->read(file->file, to, frames, got);
}

Error af_seek(AudioFile *file, uint32_t frame)
{
    return file->format->seek(file->file, frame);
}

uint32_t af_tell(const AudioFile *file)
{
    return file->format->tell(file->file);
}

void af_close(AudioFile *file)
{
    if (!file)
        return;
    file->format->close(file->file);
    free(file);
}

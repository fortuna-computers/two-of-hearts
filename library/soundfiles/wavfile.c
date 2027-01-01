/* The WAV reader: see wavfile.h. From Ace of Clubs' sdk/wav. */
#include "wavfile.h"

#include <stdlib.h>
#include <string.h>

#include "source.h"

#define RAW_BUFFER 4096

struct WavFile {
    Source source;
    uint64_t data_at;
    uint32_t frames, next;
    int block; /* bytes of a frame in the file */
    int bits, file_channels, channels;
    bool is_float;
    Error pending; /* of a read that gave some frames: the next one returns it */
    uint8_t buffer[RAW_BUFFER];
};

static uint32_t le16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

/* `size` bytes from `at` into w->buffer. ERROR_SOUND_FORMAT if the source ends first: a header is cut short. */
static Error get(WavFile *w, uint64_t at, size_t size)
{
    size_t got;
    Error e = source_read(&w->source, at, w->buffer, size, &got);

    if (e != OK)
        return e;
    return got == size ? OK : ERROR_SOUND_FORMAT;
}

/* The "fmt " part, which is in w->buffer. */
static Error parse_format(WavFile *w, uint32_t size, uint32_t *rate)
{
    const uint8_t *f = w->buffer;
    uint32_t tag = le16(f), channels = le16(f + 2), align = le16(f + 12), bits = le16(f + 14);

    *rate = le32(f + 4);
    if (tag == 0xfffe) { /* "extensible": the encoding is in the first two bytes of the subformat */
        if (size < 40)
            return ERROR_SOUND_FORMAT;
        tag = le16(f + 24);
    }
    bool is_integer = tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    bool is_float = tag == 3 && bits == 32;

    if (!channels || !(is_integer || is_float) || align != channels * (bits / 8) || align > RAW_BUFFER ||
        *rate < 8000 || *rate > 48000)
        return ERROR_SOUND_FORMAT;
    w->file_channels = (int)channels;
    w->channels = channels > 2 ? 2 : (int)channels;
    w->bits = (int)bits;
    w->is_float = is_float;
    w->block = (int)align;
    return OK;
}

/* Finds the format and the samples. */
static Error parse(WavFile *w, uint32_t *rate)
{
    Error e = get(w, 0, 12);

    if (e != OK)
        return e;
    if (memcmp(w->buffer, "RIFF", 4) || memcmp(w->buffer + 8, "WAVE", 4))
        return ERROR_SOUND_FORMAT;

    bool have_format = false;

    for (uint64_t at = 12;;) {
        e = get(w, at, 8);
        if (e != OK)
            return e; /* also with no "data" part */

        uint32_t size = le32(w->buffer + 4);
        uint64_t body = at + 8;

        if (!memcmp(w->buffer, "fmt ", 4)) {
            if (size < 16 || size > RAW_BUFFER)
                return ERROR_SOUND_FORMAT;
            e = get(w, body, size);
            if (e == OK)
                e = parse_format(w, size, rate);
            if (e != OK)
                return e;
            have_format = true;
        } else if (!memcmp(w->buffer, "data", 4)) {
            if (!have_format)
                return ERROR_SOUND_FORMAT;

            uint64_t there = w->source.size - body, data = size;

            /* Programs that don't know the size write 0 or the largest one. */
            if (size == 0 || size == UINT32_MAX || data > there)
                data = there;
            w->data_at = body;
            w->frames = (uint32_t)(data / (uint64_t)w->block);
            return OK;
        }
        at = body + size + (size & 1); /* an odd part has a byte of filling */
    }
}

/* What the two ways of opening share: w has its source, which is closed here after an error. */
static Error open_source(WavFile *w, WavFile **file, WavInfo *info)
{
    uint32_t rate = 0;
    Error e = parse(w, &rate);

    if (e != OK) {
        wavfile_close(w);
        return e;
    }
    if (info)
        *info = (WavInfo){ .rate = rate,
                           .channels = w->channels,
                           .frames = w->frames,
                           .file_bits = w->bits,
                           .file_float = w->is_float,
                           .file_channels = w->file_channels };
    *file = w;
    return OK;
}

Error wavfile_open(const char *path, WavFile **file, WavInfo *info)
{
    *file = NULL;

    WavFile *w = calloc(1, sizeof *w);

    if (!w)
        return ERROR_NO_MEMORY;

    Error e = source_open(&w->source, path);

    if (e != OK) {
        free(w);
        return e;
    }
    return open_source(w, file, info);
}

Error wavfile_open_memory(const void *from, size_t size, WavFile **file, WavInfo *info)
{
    *file = NULL;
    if (!from)
        return ERROR_BAD_REQUEST;

    WavFile *w = calloc(1, sizeof *w);

    if (!w)
        return ERROR_NO_MEMORY;
    source_open_memory(&w->source, from, size);
    return open_source(w, file, info);
}

void wavfile_close(WavFile *w)
{
    if (!w)
        return;
    source_close(&w->source);
    free(w);
}

/* One sample of the file, as 16 bits. */
static int16_t sample(const WavFile *w, const uint8_t *p)
{
    switch (w->bits) {
    case 8:
        return (int16_t)((p[0] - 128) * 256);
    case 16:
        return (int16_t)le16(p);
    case 24:
        return (int16_t)le16(p + 1);
    default:
        if (!w->is_float)
            return (int16_t)le16(p + 2);

        uint32_t bits = le32(p);
        float x;

        memcpy(&x, &bits, 4);
        if (x != x) /* not a number */
            return 0;
        if (x > 1.0f)
            x = 1.0f;
        if (x < -1.0f)
            x = -1.0f;
        return (int16_t)(x * 32767.0f);
    }
}

Error wavfile_read(WavFile *w, int16_t *to, size_t frames, size_t *got)
{
    *got = 0;
    if (!frames)
        return OK;
    if (w->pending != OK) {
        Error e = w->pending;

        w->pending = OK;
        return e;
    }

    const size_t per_buffer = RAW_BUFFER / (size_t)w->block;
    const int sample_bytes = w->bits / 8;

    while (*got < frames && w->next < w->frames) {
        size_t count = frames - *got, bytes;

        if (count > w->frames - w->next)
            count = w->frames - w->next;
        if (count > per_buffer)
            count = per_buffer;

        Error e = source_read(&w->source, w->data_at + (uint64_t)w->next * (uint64_t)w->block, w->buffer,
                              count * (size_t)w->block, &bytes);
        size_t whole = bytes / (size_t)w->block;
        const uint8_t *p = w->buffer;

        for (size_t i = 0; i < whole; i++, p += w->block)
            for (int c = 0; c < w->channels; c++)
                *to++ = sample(w, p + c * sample_bytes);
        w->next += (uint32_t)whole;
        *got += whole;

        if (e != OK) {
            if (!*got)
                return e;
            w->pending = e;
            break;
        }
        if (whole < count) /* the file got shorter while open */
            break;
    }
    return *got ? OK : ERROR_STREAM_END;
}

Error wavfile_seek(WavFile *w, uint32_t frame)
{
    w->next = frame > w->frames ? w->frames : frame;
    w->pending = OK;
    return OK;
}

uint32_t wavfile_tell(const WavFile *w)
{
    return w->next;
}

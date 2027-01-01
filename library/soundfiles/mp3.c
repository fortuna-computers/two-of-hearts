/* The MP3 reader: see mp3.h. From Ace of Clubs' sdk/mp3: minimp3, the decoder, with the handling of a file that it
 * lacks: tags skipped, the length from a Xing/Info header or an estimate, and seek. */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include <minimp3.h>

#include "mp3.h"

#include <stdlib.h>
#include <string.h>

#include "source.h"

#define IN_BUFFER    16384
#define REFILL_BELOW 4096  /* more than two of the largest frames */
#define PREROLL      3     /* frames decoded and lost after a seek */
#define FIND_LIMIT   65536 /* how far from the data's start the first frame may be */

struct Mp3File {
    Source source;
    uint64_t start, end; /* the audio data, between the tags */
    uint64_t base;       /* the first frame, the Xing one if there is one */
    uint64_t first;      /* the first frame with sound */
    uint64_t xing_bytes; /* 0: none */
    uint8_t toc[100];
    bool has_toc;
    uint32_t frames, next_frame;
    int rate, channels;
    int frame_samples; /* of an MP3 frame */
    mp3dec_t decoder;
    uint8_t in[IN_BUFFER];
    size_t in_at, in_end; /* what the decoder hasn't taken is in[in_at..in_end) */
    uint64_t in_next;     /* where in the source in[in_end] comes from */
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int pcm_at, pcm_end; /* frames not given yet */
    Error pending;       /* of a read that gave some frames: the next one returns it */
};

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }

/* Moves what is left to the front of the buffer and fills the rest, up to m->end. After an error what was read
 * before it is kept, and the next call goes on from there. */
static Error fill(Mp3File *m)
{
    size_t left = m->in_end - m->in_at;

    memmove(m->in, m->in + m->in_at, left);
    m->in_at = 0;
    m->in_end = left;
    if (m->in_next >= m->end)
        return OK;

    size_t wanted = IN_BUFFER - left, got;

    if (wanted > m->end - m->in_next)
        wanted = (size_t)(m->end - m->in_next);

    Error e = source_read(&m->source, m->in_next, m->in + left, wanted, &got);

    m->in_end += got;
    m->in_next += got;
    if (e == OK && got < wanted) /* the file got shorter */
        m->end = m->in_next;
    return e;
}

/* Where in the source the first byte is that the decoder hasn't taken. */
static uint64_t taken_to(const Mp3File *m) { return m->in_next - (m->in_end - m->in_at); }

/* Points the input at `at` and resets the decoder. */
static Error rewind_to(Mp3File *m, uint64_t at)
{
    mp3dec_init(&m->decoder);
    m->in_at = m->in_end = 0;
    m->in_next = at < m->end ? at : m->end;
    m->pcm_at = m->pcm_end = 0;
    return fill(m);
}

/* One call of the decoder. *samples is how many frames are in m->pcm, 0 if it only skipped bytes: call again.
 * ERROR_STREAM_END: there is no more data. `frame`, unless NULL, gets the bytes of the MP3 frame, until the next
 * call. */
static Error step(Mp3File *m, int *samples, mp3dec_frame_info_t *info, const uint8_t **frame)
{
    *samples = 0;
    if (m->in_end - m->in_at < REFILL_BELOW) {
        Error e = fill(m);

        if (e != OK)
            return e;
    }
    if (m->in_end == m->in_at)
        return ERROR_STREAM_END;

    size_t at = m->in_at;
    int n = mp3dec_decode_frame(&m->decoder, m->in + at, (int)(m->in_end - at), m->pcm, info);

    if (!info->frame_bytes) { /* no frame in what we have */
        if (m->in_next >= m->end) {
            m->in_at = m->in_end;
            return ERROR_STREAM_END;
        }
        m->in_at = m->in_end - 4; /* which may be the start of a header */
        return OK;
    }
    m->in_at += (size_t)info->frame_bytes;
    if (frame)
        *frame = m->in + at + info->frame_offset;
    /* Another number of channels in the middle would garble what is given: such a frame is skipped. */
    if (!m->channels || info->channels == m->channels)
        *samples = n;
    return OK;
}

/* Skips the tags: ID3v2 at the start, ID3v1 and APE at the end. Sets start and end. */
static Error find_range(Mp3File *m)
{
    uint8_t h[32];
    size_t got;

    m->start = 0;
    m->end = m->source.size;

    Error e = source_read(&m->source, 0, h, 10, &got);

    if (e != OK)
        return e;
    if (got == 10 && !memcmp(h, "ID3", 3) && h[3] < 0xff && !((h[6] | h[7] | h[8] | h[9]) & 0x80)) {
        uint64_t size = (uint64_t)h[6] << 21 | (uint64_t)h[7] << 14 | (uint64_t)h[8] << 7 | h[9];

        m->start = 10 + size + (h[5] & 0x10 ? 10 : 0);
        if (m->start > m->end)
            m->start = m->end;
    }
    if (m->end - m->start >= 128) {
        e = source_read(&m->source, m->end - 128, h, 3, &got);
        if (e != OK)
            return e;
        if (got == 3 && !memcmp(h, "TAG", 3))
            m->end -= 128;
    }
    if (m->end - m->start >= 32) {
        e = source_read(&m->source, m->end - 32, h, 32, &got);
        if (e != OK)
            return e;
        if (got == 32 && !memcmp(h, "APETAGEX", 8)) {
            uint64_t size = le32(h + 12); /* the items and this footer */

            if (le32(h + 20) & 0x80000000u) /* and a header */
                size += 32;
            if (size <= m->end - m->start)
                m->end -= size;
        }
    }
    return OK;
}

/* Looks for a Xing or Info header in the first frame. True if there is one; *count is its number of MP3 frames, or
 * 0. */
static bool parse_xing(Mp3File *m, const uint8_t *frame, int size, Mp3Info *info, uint32_t *count)
{
    bool mpeg1 = ((frame[1] >> 3) & 3) == 3;
    bool mono = (frame[3] >> 6) == 3;
    int at = 4 + (frame[1] & 1 ? 0 : 2) + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));

    *count = 0;
    if (size < at + 8 || (memcmp(frame + at, "Xing", 4) && memcmp(frame + at, "Info", 4)))
        return false;
    info->vbr = frame[at] == 'X';

    uint32_t flags = be32(frame + at + 4);
    const uint8_t *q = frame + at + 8, *stop = frame + size;

    if ((flags & 1) && q + 4 <= stop) {
        *count = be32(q);
        q += 4;
    }
    if ((flags & 2) && q + 4 <= stop) {
        m->xing_bytes = be32(q);
        q += 4;
    }
    if ((flags & 4) && q + 100 <= stop) {
        memcpy(m->toc, q, 100);
        m->has_toc = true;
    }
    return true;
}

/* Finds the first frame, and what the file says of itself. */
static Error parse(Mp3File *m, Mp3Info *info)
{
    Error e = find_range(m);

    if (e == OK)
        e = rewind_to(m, m->start);
    if (e != OK)
        return e;

    mp3dec_frame_info_t f;
    const uint8_t *frame = NULL;
    int samples = 0;

    while (!samples) {
        uint64_t before = taken_to(m);

        if (before - m->start > FIND_LIMIT)
            return ERROR_SOUND_FORMAT;
        e = step(m, &samples, &f, &frame);
        if (e != OK)
            return e == ERROR_STREAM_END ? ERROR_SOUND_FORMAT : e;
        if (samples)
            m->base = before + (uint64_t)f.frame_offset;
    }

    /* Only layer III is decoded (MINIMP3_ONLY_MP3), so any frame that was is one. */
    int size = f.frame_bytes - f.frame_offset;

    m->rate = f.hz;
    m->channels = f.channels;
    m->frame_samples = ((frame[1] >> 3) & 3) == 3 ? 1152 : 576;
    *info = (Mp3Info){ .rate = (uint32_t)f.hz, .channels = f.channels, .kbps = f.bitrate_kbps };

    uint32_t count;
    bool has_xing = parse_xing(m, frame, size, info, &count);

    m->first = has_xing ? m->base + (uint64_t)size : m->base;
    if (count) {
        uint64_t header = m->first - m->base; /* the Xing frame, which the count leaves out */

        info->exact = true;
        info->frames = count * (uint32_t)m->frame_samples;
        if (m->xing_bytes > header && info->frames)
            info->kbps = (int)(((m->xing_bytes - header) * 8 * (uint64_t)m->rate / info->frames + 500) / 1000);
    } else if (info->kbps > 0) {
        info->frames = (uint32_t)((m->end - m->first) * 8 * (uint64_t)m->rate / ((uint64_t)info->kbps * 1000));
    } else {
        info->frames = (uint32_t)((m->end - m->first) / (uint64_t)size) * (uint32_t)m->frame_samples;
    }
    m->frames = info->frames;
    return rewind_to(m, m->first);
}

/* What the two ways of opening share: m has its source, which is closed here after an error. */
static Error open_source(Mp3File *m, Mp3File **file, Mp3Info *info)
{
    Mp3Info found;
    Error e = parse(m, &found);

    if (e != OK) {
        mp3_close(m);
        return e;
    }
    if (info)
        *info = found;
    *file = m;
    return OK;
}

Error mp3_open(const char *path, Mp3File **file, Mp3Info *info)
{
    *file = NULL;

    Mp3File *m = calloc(1, sizeof *m);

    if (!m)
        return ERROR_NO_MEMORY;

    Error e = source_open(&m->source, path);

    if (e != OK) {
        free(m);
        return e;
    }
    return open_source(m, file, info);
}

Error mp3_open_memory(const void *from, size_t size, Mp3File **file, Mp3Info *info)
{
    *file = NULL;
    if (!from)
        return ERROR_BAD_REQUEST;

    Mp3File *m = calloc(1, sizeof *m);

    if (!m)
        return ERROR_NO_MEMORY;
    source_open_memory(&m->source, from, size);
    return open_source(m, file, info);
}

void mp3_close(Mp3File *m)
{
    if (!m)
        return;
    source_close(&m->source);
    free(m);
}

Error mp3_read(Mp3File *m, int16_t *to, size_t frames, size_t *got)
{
    *got = 0;
    if (!frames)
        return OK;
    if (m->pending != OK) {
        Error e = m->pending;

        m->pending = OK;
        return e;
    }
    while (*got < frames) {
        if (m->pcm_at >= m->pcm_end) {
            mp3dec_frame_info_t f;
            int samples;
            Error e = step(m, &samples, &f, NULL);

            if (e == ERROR_STREAM_END)
                break;
            if (e != OK) {
                if (!*got)
                    return e;
                m->pending = e;
                break;
            }
            if (samples) {
                m->pcm_at = 0;
                m->pcm_end = samples;
            }
            continue;
        }

        size_t count = (size_t)(m->pcm_end - m->pcm_at);

        if (count > frames - *got)
            count = frames - *got;
        memcpy(to, m->pcm + m->pcm_at * m->channels, count * (size_t)m->channels * sizeof(int16_t));
        to += count * (size_t)m->channels;
        m->pcm_at += (int)count;
        m->next_frame += (uint32_t)count;
        *got += count;
    }
    return *got ? OK : ERROR_STREAM_END;
}

/* Where to start decoding for a frame below m->frames. */
static uint64_t seek_byte(const Mp3File *m, uint32_t frame)
{
    if (!m->has_toc)
        return m->first + (m->end - m->first) * frame / m->frames;

    /* t: the position in 1/256 of a step of the table, which maps each hundredth to 1/256 of the bytes; in between
     * it is a line. */
    uint64_t t = (uint64_t)frame * 100 * 256 / m->frames;
    unsigned i = (unsigned)(t >> 8), rest = (unsigned)(t & 255);
    int a = m->toc[i], b = i < 99 ? m->toc[i + 1] : 256;
    uint64_t share = (uint64_t)(a * 256 + (b - a) * (int)rest); /* of 65536 */
    uint64_t total = m->xing_bytes ? m->xing_bytes : m->end - m->base;

    return m->base + total * share / 65536;
}

Error mp3_seek(Mp3File *m, uint32_t frame)
{
    if (frame > m->frames)
        frame = m->frames;
    m->pending = OK;
    m->next_frame = frame;
    if (!frame || !m->frames) {
        m->next_frame = 0;
        return rewind_to(m, m->first);
    }
    if (frame == m->frames) {
        m->in_at = m->in_end = 0;
        m->in_next = m->end;
        m->pcm_at = m->pcm_end = 0;
        return OK;
    }

    /* The first frames after a jump lack what came before them and decode to nothing: begin PREROLL frames early, so
     * that the first one that does decode is near the target. */
    uint64_t at = seek_byte(m, frame);
    uint64_t early = PREROLL * (m->end - m->first) * (uint64_t)m->frame_samples / m->frames;

    at = at > m->first + early ? at - early : m->first;

    Error e = rewind_to(m, at);
    int samples = 0;

    while (e == OK && !samples) {
        mp3dec_frame_info_t f;

        e = step(m, &samples, &f, NULL);
    }
    m->pcm_at = 0;
    m->pcm_end = samples;
    return e == ERROR_STREAM_END ? OK : e;
}

uint32_t mp3_tell(const Mp3File *m)
{
    return m->next_frame;
}

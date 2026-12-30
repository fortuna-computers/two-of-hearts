#include "audio/samples.h"

#include <string.h>

#include "audio/audio.h"
#include "audio/wav.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver.h"

#define START_MS 20 /* that a stream has before it plays, so that a slow start doesn't stutter */
#define STEP 65536  /* from one sample of the stream to the next */

typedef enum { UNUSED, OPEN, CLOSED /* and it plays to its end */ } StreamState;

typedef struct {
    Resource resource; /* first */
    StreamState state;
    WavReader header;
    uint32_t left; /* bytes of samples that are still to come, as the header says */

    /* What came and wasn't played: a ring, in the stream's own format. NULL until the header ended. */
    uint8_t *buffer;
    size_t size, start, used;
    unsigned frame; /* bytes of a sample, of all channels */

    bool sounding;
    int before, after; /* two samples of the stream, and where between them the speaker is */
    unsigned position; /* in 1/STEP */
    bool after_is_last;
    int level;                   /* the last sample that was heard */
    unsigned fade, fade_samples; /* how many are left of those that go to silence, and all of them */
} SampleStream;

static SampleStream *streams; /* AUDIO_SAMPLE_STREAMS */
unsigned samples_streams;

/* ---- What a stream has. All with audio_lock ---- */

static size_t bytes_of_ms(const SampleStream *s, unsigned ms)
{
    return (size_t)s->header.rate * ms / 1000 * s->frame;
}

/* No sample comes any more. */
static bool has_ended(const SampleStream *s)
{
    return s->state == CLOSED || s->left == 0;
}

static bool can_start(const SampleStream *s)
{
    if (!s->buffer)
        return false;
    return s->used >= (has_ended(s) ? s->frame : bytes_of_ms(s, START_MS));
}

static bool has_sound(const SampleStream *s)
{
    return s->sounding || s->fade > 0 || can_start(s);
}

static void free_stream(SampleStream *s)
{
    mem_free(s->buffer);
    s->buffer = NULL;
    s->state = UNUSED;
}

/* ---- Writing. With the lock ---- */

static Error take_header(SampleStream *s, const uint8_t *from, size_t size, size_t *taken)
{
    WavStatus status = wav_take(&s->header, from, size, taken);

    if (status == WAV_WRONG)
        return ERROR_SOUND_FORMAT;
    if (status == WAV_HEADER)
        return OK;
    s->frame = s->header.channels * s->header.bits / 8;
    s->left = s->header.size;
    s->size = bytes_of_ms(s, AUDIO_BUFFER_MS);
    s->buffer = mem_alloc(s->size);
    return s->buffer ? OK : ERROR_NO_MEMORY; /* the next write tries again */
}

/* What fits. All, if it comes after the last sample: it is thrown away. */
static size_t take_samples(SampleStream *s, const uint8_t *from, size_t size)
{
    size_t room = s->size - s->used, end = (s->start + s->used) % s->size;

    if (s->left == 0)
        return size;
    if (size > room)
        size = room;
    if (size > s->left)
        size = s->left;
    size_t first = size < s->size - end ? size : s->size - end;
    memcpy(s->buffer + end, from, first);
    memcpy(s->buffer, from + first, size - first);
    s->used += size;
    s->left -= (uint32_t)size;
    return size;
}

/* Would a write take anything? */
static Error ask_room(const SampleStream *s)
{
    if (s->header.status == WAV_WRONG)
        return ERROR_SOUND_FORMAT;
    return s->buffer && s->left > 0 && s->used == s->size ? ERROR_NOTHING_NOW : OK;
}

static Error write_stream(Resource *resource, const void *from, size_t size, size_t *written)
{
    SampleStream *s = (SampleStream *)resource;
    size_t taken = 0;

    lock(&audio_lock);
    Error e = ask_room(s);
    if (e == OK && from) {
        if (!s->buffer)
            e = take_header(s, from, size, &taken);
        if (e == OK && s->buffer)
            taken += take_samples(s, (const uint8_t *)from + taken, size - taken);
        *written = taken;
    }
    bool wake = !s->sounding && can_start(s);
    unlock(&audio_lock);
    if (wake)
        audio_wake();
    return e;
}

/* ---- Opening and closing ---- */

static void close_stream(Resource *resource)
{
    SampleStream *s = (SampleStream *)resource;

    lock(&audio_lock);
    s->state = CLOSED;
    samples_streams--;
    bool sounds = has_sound(s);
    if (!sounds)
        free_stream(s);
    unlock(&audio_lock);
    if (sounds)
        audio_wake();
}

bool samples_prepare(void)
{
    if (streams)
        return true;
    SampleStream *new = mem_alloc(AUDIO_SAMPLE_STREAMS * sizeof *new);
    if (!new)
        return false;
    memset(new, 0, AUDIO_SAMPLE_STREAMS * sizeof *new);
    lock(&audio_lock);
    streams = new;
    unlock(&audio_lock);
    return true;
}

Error samples_open(Resource **resource)
{
    static const Resource functions = { .type = RESOURCE_STREAM, .write = write_stream,
                                        .close = close_stream };
    int i = 0;

    lock(&audio_lock);
    while (i < AUDIO_SAMPLE_STREAMS && streams[i].state != UNUSED)
        i++;
    if (i < AUDIO_SAMPLE_STREAMS) {
        streams[i] = (SampleStream){ .resource = functions, .state = OPEN };
        wav_init(&streams[i].header);
        samples_streams++;
        *resource = &streams[i].resource;
    }
    unlock(&audio_lock);
    return i < AUDIO_SAMPLE_STREAMS ? OK : ERROR_TOO_MANY_OPEN;
}

/* ---- Playing. In the thread, with the lock but for samples_add ---- */

bool samples_waiting(void)
{
    for (int i = 0; i < AUDIO_SAMPLE_STREAMS; i++)
        if (streams[i].state != UNUSED && has_sound(&streams[i]))
            return true;
    return false;
}

/* With 16 bits and one channel. */
static int read_sample(const SampleStream *s, const uint8_t *frame)
{
    /* Always at an even address. Both platforms have the bytes of a WAV in their own order. */
    const int16_t *both = (const int16_t *)(const void *)frame;
    bool stereo = s->header.channels == 2;

    if (s->header.bits == 8)
        return stereo ? (frame[0] + frame[1] - 256) * 128 : (frame[0] - 128) * 256;
    return stereo ? (both[0] + both[1]) / 2 : both[0];
}

/* One sample of the stream further. False: that was the last one. */
static bool advance(SampleStream *s)
{
    if (s->after_is_last)
        return false;
    s->before = s->after;
    if (s->used < s->frame) {
        s->after_is_last = true;
        return true;
    }
    s->after = read_sample(s, s->buffer + s->start);
    s->start = s->start + s->frame == s->size ? 0 : s->start + s->frame;
    s->used -= s->frame;
    return true;
}

static void start_sound(SampleStream *s)
{
    s->sounding = true;
    s->after_is_last = false;
    s->before = s->after = 0;
    s->position = 2 * STEP; /* so that the first one is read, and then is `before` */
}

/* From the last sample to silence in 1 ms, so that it doesn't click. */
static void end_sound(SampleStream *s, unsigned rate)
{
    s->sounding = false;
    s->fade = s->fade_samples = rate / 1000;
}

/* Until the speaker is between `before` and `after`. False: there are no more. */
static bool find_place(SampleStream *s)
{
    while (s->position >= STEP) {
        if (!advance(s))
            return false;
        s->position -= STEP;
    }
    return true;
}

/* As many samples as it has, at most count. Returns how many. */
static unsigned add_sound(SampleStream *s, int32_t *sum, unsigned count, unsigned step)
{
    unsigned i = 0;

    while (i < count && find_place(s)) {
        int from = s->before, way = s->after - from, level = 0;
        unsigned position = s->position;

        /* All those between the same two samples of the stream. Half of the position, so that it fits in 32
         * bits. */
        for (; i < count && position < STEP; i++, position += step)
            sum[i] += level = from + way * (int)(position / 2) / (STEP / 2);
        s->position = position;
        s->level = level;
    }
    return i;
}

static void add_stream(SampleStream *s, int32_t *sum, unsigned count, unsigned rate)
{
    unsigned step = (unsigned)((uint64_t)s->header.rate * STEP / rate), i = 0;

    if (!s->sounding && s->fade == 0)
        start_sound(s);
    if (s->sounding) {
        i = add_sound(s, sum, count, step);
        if (i < count)
            end_sound(s, rate);
    }
    for (; s->fade > 0 && i < count; i++) {
        s->fade--;
        sum[i] += s->level * (int)s->fade / (int)s->fade_samples;
    }
}

bool samples_add(int32_t *sum, unsigned count, unsigned rate)
{
    bool any = false;

    for (int i = 0; i < AUDIO_SAMPLE_STREAMS; i++) {
        SampleStream *s = &streams[i];

        lock(&audio_lock); /* for each, so that no writer waits long */
        bool sounds = s->state != UNUSED && has_sound(s);
        size_t used = s->used;
        if (sounds) {
            add_stream(s, sum, count, rate);
            any = true;
        }
        bool has_room = sounds && s->state == OPEN && s->used < used;
        if (sounds && s->state == CLOSED && !has_sound(s))
            free_stream(s);
        unlock(&audio_lock);
        if (has_room)
            resolver_ready(&s->resource);
    }
    return any;
}

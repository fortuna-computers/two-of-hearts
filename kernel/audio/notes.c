#include "audio/notes.h"

#include <string.h>

#include "audio/audio.h"
#include "audio/midi.h"
#include "audio/synth.h"
#include "platform.h"
#include "platform_limits.h"
#include "resolver.h"

typedef enum { UNUSED, OPEN, CLOSED /* the thread hasn't ended it yet */ } StreamState;

typedef struct {
    Resource resource; /* first */
    StreamState state;
    uint8_t queue[AUDIO_MIDI_QUEUE_SIZE]; /* a ring: what came and the thread didn't take yet */
    size_t start, used;
    Midi midi; /* from the open to the end, only the thread's */
} NoteStream;

/* A note of notes_try. */
typedef struct {
    bool used, begun;
    bool drum;
    uint8_t instrument, key;
    uint32_t left_us; /* of sound, until it is let go */
} Tried;

#define DRUM_US 200000 /* some hold until they are let go */
#define DRUM_CHANNEL 9
#define TRIED_VELOCITY 100
/* Each instrument has a channel of its own, so that they don't change each other. */
_Static_assert(NOTES_TRIED_MOST <= DRUM_CHANNEL, "a channel for each");

/* All that waits for the first open: a computer without sound doesn't pay for it. */
typedef struct {
    NoteStream streams[AUDIO_MIDI_STREAMS]; /* with audio_lock, but for `midi` and the used bytes of `queue` */
    Tried tried[NOTES_TRIED_MOST];          /* with audio_lock */
    Midi tried_midi;                        /* only the thread's */
} Notes;

static Notes *notes;
unsigned notes_sounding, notes_streams;

/* The thread's own. */
static Synth *synth;
static unsigned synth_rate; /* 0: it isn't ready */

/* ---- Writing and closing ---- */

/* What fits. */
static size_t put(NoteStream *s, const uint8_t *from, size_t size)
{
    size_t room = sizeof s->queue - s->used, end = (s->start + s->used) % sizeof s->queue;

    if (size > room)
        size = room;
    size_t first = size < sizeof s->queue - end ? size : sizeof s->queue - end;
    memcpy(s->queue + end, from, first);
    memcpy(s->queue, from + first, size - first);
    s->used += size;
    return size;
}

static Error write_stream(Resource *resource, const void *from, size_t size, size_t *written)
{
    NoteStream *s = (NoteStream *)resource;

    lock(&audio_lock);
    Error e = s->used == sizeof s->queue ? ERROR_NOTHING_NOW : OK;
    if (e == OK && from)
        *written = put(s, from, size);
    unlock(&audio_lock);
    if (e == OK && from) /* always: the thread may be about to sleep, with other bytes taken */
        audio_wake();
    return e;
}

/* The thread ends it, since only it touches the synthesizer. */
static void close_stream(Resource *resource)
{
    lock(&audio_lock);
    ((NoteStream *)resource)->state = CLOSED;
    notes_streams--;
    unlock(&audio_lock);
    audio_wake();
}

/* ---- Opening ---- */

bool notes_prepare(void)
{
    if (notes)
        return true;
    Notes *new = mem_alloc(sizeof *new);
    void *memory = mem_alloc(synth_size(AUDIO_VOICES));
    if (!new || !memory) {
        mem_free(new);
        mem_free(memory);
        return false;
    }
    memset(new, 0, sizeof *new);
    midi_init(&new->tried_midi);
    synth = memory;
    notes = new;
    return true;
}

Error notes_open(Resource **resource)
{
    int i = 0;

    lock(&audio_lock);
    while (i < AUDIO_MIDI_STREAMS && notes->streams[i].state != UNUSED)
        i++;
    if (i < AUDIO_MIDI_STREAMS) {
        NoteStream *s = &notes->streams[i];

        s->resource = (Resource){ .type = RESOURCE_STREAM, .write = write_stream,
                                  .close = close_stream };
        s->state = OPEN;
        notes_streams++;
        s->start = s->used = 0;
        midi_init(&s->midi);
        *resource = &s->resource;
    }
    unlock(&audio_lock);
    return i < AUDIO_MIDI_STREAMS ? OK : ERROR_TOO_MANY_OPEN;
}

/* ---- Notes to try ---- */

static Error try(Tried note)
{
    int i = 0;

    lock(&audio_lock);
    while (i < NOTES_TRIED_MOST && notes->tried[i].used)
        i++;
    if (i < NOTES_TRIED_MOST)
        notes->tried[i] = note;
    unlock(&audio_lock);
    if (i == NOTES_TRIED_MOST)
        return ERROR_TOO_MANY_OPEN;
    audio_wake();
    return OK;
}

Error notes_try(uint8_t instrument, uint8_t key, unsigned ms)
{
    return try((Tried){ .used = true, .instrument = instrument, .key = key, .left_us = ms * 1000 });
}

Error notes_try_drum(uint8_t key)
{
    return try((Tried){ .used = true, .drum = true, .key = key, .left_us = DRUM_US });
}

/* ---- In the thread ---- */

static void start_tried(uint8_t channel, const Tried *t)
{
    bool ours = t->instrument == NOTES_BEEP;
    const uint8_t instrument[] = { 0xb0 | channel, 0, ours, 0xc0 | channel, ours ? 0 : t->instrument };
    const uint8_t note[] = { 0x90 | channel, t->key, TRIED_VELOCITY };

    if (!t->drum)
        midi_take(&notes->tried_midi, synth, instrument, sizeof instrument);
    midi_take(&notes->tried_midi, synth, note, sizeof note);
}

static void end_tried(uint8_t channel, const Tried *t)
{
    const uint8_t message[] = { 0x80 | channel, t->key, 0 };

    midi_take(&notes->tried_midi, synth, message, sizeof message);
}

/* True: at least one wasn't let go yet. */
static bool take_tried(void)
{
    bool any = false;

    for (int i = 0; i < NOTES_TRIED_MOST; i++) {
        lock(&audio_lock);
        const Tried t = notes->tried[i];
        bool begins = t.used && !t.begun, ends = t.begun && t.left_us == 0;
        if (begins)
            notes->tried[i].begun = true;
        if (ends)
            notes->tried[i] = (Tried){ 0 };
        unlock(&audio_lock);

        uint8_t channel = t.drum ? DRUM_CHANNEL : (uint8_t)i;
        if (begins)
            start_tried(channel, &t);
        if (ends)
            end_tried(channel, &t);
        any |= t.used && !ends;
    }
    return any;
}

/* The time that they sound is counted in samples, so that a late piece doesn't make them shorter. */
static void count_tried(uint32_t us)
{
    lock(&audio_lock);
    for (int i = 0; i < NOTES_TRIED_MOST; i++)
        if (notes->tried[i].begun)
            notes->tried[i].left_us -= us < notes->tried[i].left_us ? us : notes->tried[i].left_us;
    unlock(&audio_lock);
}

/* What was in the queue when it began. The bytes are read without the lock: nobody writes where they are
 * until they count as taken. */
static void take_stream(NoteStream *s)
{
    lock(&audio_lock);
    StreamState state = s->state;
    size_t start = s->start, used = state == UNUSED ? 0 : s->used;
    unlock(&audio_lock);
    if (state == UNUSED)
        return;

    size_t first = used < sizeof s->queue - start ? used : sizeof s->queue - start;
    midi_take(&s->midi, synth, s->queue + start, first);
    midi_take(&s->midi, synth, s->queue, used - first);
    if (state == CLOSED) /* so nothing came after those */
        midi_end(&s->midi, synth);

    lock(&audio_lock);
    bool was_full = s->used == sizeof s->queue;
    s->start = (start + used) % sizeof s->queue;
    s->used -= used;
    if (state == CLOSED)
        s->state = UNUSED;
    bool has_room = was_full && used > 0 && s->state == OPEN;
    unlock(&audio_lock);
    if (has_room)
        resolver_ready(&s->resource);
}

bool notes_take(unsigned rate)
{
    if (rate != synth_rate) { /* another speaker: what sounds is lost */
        synth_init(synth, AUDIO_VOICES, rate);
        synth_rate = rate;
    }
    for (int i = 0; i < AUDIO_MIDI_STREAMS; i++)
        take_stream(&notes->streams[i]);
    bool waiting = take_tried();
    unsigned sounding = synth_notes(synth);

    lock(&audio_lock);
    notes_sounding = sounding;
    unlock(&audio_lock);
    return waiting || sounding > 0;
}

bool notes_add(int32_t *sum, unsigned count, unsigned rate)
{
    bool any = notes_take(rate);

    synth_add(synth, sum, count); /* also without notes: one that was stopped fades for 1 ms */
    count_tried((uint32_t)((uint64_t)count * 1000000 / rate));
    return any;
}

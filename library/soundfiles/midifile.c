/* The reader of MIDI files: see midifile.h. */
#include "midifile.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "source.h"

#define FILE_MAX (4u << 20)
#define TRACKS_MAX 65535
#define EXCLUSIVE_MAX 256 /* the longest message from F0 that is given, whole */
#define FIRST_TEMPO 500000 /* microseconds for a quarter note, until the file says another */
#define US_MAX (UINT32_MAX * UINT64_C(1000)) /* the time stops here, so that it fits in when_ms */

#define CHANNELS 16
#define RESTORED_MAX 12 /* messages that set a channel as it was: see restore_channel */

typedef struct {
    const uint8_t *at, *end;
    uint64_t tick;  /* of the event at `at` */
    uint8_t status; /* the first byte of the last message, for one that comes without it. 0: none */
    bool ended;
} Track;

/* A message where it is in the file, which may lack its first byte. */
typedef struct {
    uint8_t first;
    const uint8_t *rest;
    size_t rest_size;
} Message;

/* What the messages before a jump have set in a channel. -1: nothing. */
typedef struct {
    int bank, instrument;
    int instrument_bank; /* the bank when the instrument was chosen: a later one counts only for the next choice */
    int volume, expression, pedal, bend;
    int bend_range;
    int parameter_high, parameter_low; /* which parameter a Bn 6 changes. 127 and 127: none */
} Channel;

struct MidiFile {
    const uint8_t *data;
    size_t size;
    uint8_t *loaded; /* the same, if it is ours to free */
    uint32_t division; /* ticks in a quarter note */

    Track *tracks;
    int track_count;
    uint32_t tempo;
    uint64_t tick, us;
    uint64_t us_rest; /* of the divisions by `division`, so that a long song doesn't drift */

    /* What a jump left to give first: messages from F0, those of the channels, and the first one after them. */
    uint32_t jump_ms;
    Message *exclusives;
    size_t exclusive_count, exclusive_room, exclusive_next;
    uint8_t restored[CHANNELS * RESTORED_MAX][3];
    int restored_count, restored_next;
    bool has_waiting;
    Message waiting;

    uint8_t given[EXCLUSIVE_MAX]; /* the message that midifile_next gave */
};

static uint32_t be16(const uint8_t *p) { return (uint32_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return be16(p) << 16 | be16(p + 2); }

/* ---- The tracks ---- */

/* A number of 1 to 4 bytes, 7 bits in each. False: it is cut or longer. */
static bool read_number(Track *t, uint32_t *value)
{
    *value = 0;
    for (int i = 0; i < 4 && t->at < t->end; i++) {
        uint8_t byte = *t->at++;

        *value = *value << 7 | (byte & 0x7f);
        if (byte < 0x80)
            return true;
    }
    return false;
}

/* The time before the next event. Without one the track ends. */
static void read_time(Track *t)
{
    uint32_t ticks;

    if (read_number(t, &ticks))
        t->tick += ticks;
    else
        t->ended = true;
}

/* Puts the tracks of the file in `to`, each at its start, unless it is NULL. Returns how many they are. */
static int find_tracks(MidiFile *f, Track *to)
{
    const uint8_t *end = f->data + f->size;
    int count = 0;

    for (const uint8_t *at = f->data; end - at >= 8;) {
        size_t size = be32(at + 4), there = (size_t)(end - at) - 8;
        bool is_track = !memcmp(at, "MTrk", 4);

        if (size > there)
            size = there;
        if (is_track && count <= TRACKS_MAX) {
            if (to)
                to[count] = (Track){ .at = at + 8, .end = at + 8 + size };
            count++;
        }
        at += 8 + size;
    }
    return count;
}

static void go_to_start(MidiFile *f)
{
    f->tempo = FIRST_TEMPO;
    f->tick = f->us = f->us_rest = 0;
    f->exclusive_count = f->exclusive_next = 0;
    f->restored_count = f->restored_next = 0;
    f->has_waiting = false;
    find_tracks(f, f->tracks);
    for (int i = 0; i < f->track_count; i++)
        read_time(&f->tracks[i]);
}

/* The one with the next event; the first of several at the same time. NULL: all have ended. */
static Track *next_track(const MidiFile *f)
{
    Track *next = NULL;

    for (Track *t = f->tracks; t < f->tracks + f->track_count; t++)
        if (!t->ended && (!next || t->tick < next->tick))
            next = t;
    return next;
}

static void advance_time(MidiFile *f, uint64_t tick)
{
    /* One step is under 2^28 ticks, and the tempo under 2^24: it fits. */
    uint64_t parts = (tick - f->tick) * f->tempo + f->us_rest;

    f->tick = tick;
    f->us += parts / f->division;
    f->us_rest = parts % f->division;
    if (f->us > US_MAX)
        f->us = US_MAX;
}

static uint32_t now_ms(const MidiFile *f) { return (uint32_t)(f->us / 1000); }

static size_t message_data_size(uint8_t status)
{
    uint8_t type = status & 0xf0;

    return type == 0xc0 || type == 0xd0 ? 1 : 2;
}

typedef enum { EVENT_WRONG, EVENT_SKIPPED, EVENT_END, EVENT_TEMPO, EVENT_MESSAGE } EventKind;

/* The event at t->at, which it leaves behind, also a wrong one. */
static EventKind read_event(Track *t, Message *message, uint32_t *tempo)
{
    if (t->at == t->end)
        return EVENT_WRONG;

    uint8_t first = *t->at;

    if (first >= 0x80)
        t->at++;
    else
        first = t->status; /* also after F0, F7 and FF, where the standard forbids it: some files do it */
    if (first < 0x80 || (first > 0xf0 && first != 0xf7 && first != 0xff))
        return EVENT_WRONG;

    if (first < 0xf0) {
        size_t size = message_data_size(first);

        if ((size_t)(t->end - t->at) < size || t->at[0] >= 0x80 || t->at[size - 1] >= 0x80)
            return EVENT_WRONG;
        t->status = first;
        *message = (Message){ first, t->at, size };
        t->at += size;
        return EVENT_MESSAGE;
    }

    uint8_t kind = 0;
    uint32_t size;

    if (first == 0xff) {
        if (t->at == t->end)
            return EVENT_WRONG;
        kind = *t->at++;
    }
    if (!read_number(t, &size) || size > (size_t)(t->end - t->at))
        return EVENT_WRONG;

    const uint8_t *content = t->at;

    t->at += size;
    if (first == 0xff && kind == 0x2f)
        return EVENT_END;
    if (first == 0xff && kind == 0x51 && size == 3) {
        *tempo = (uint32_t)content[0] << 16 | be16(content + 1);
        return EVENT_TEMPO;
    }
    if (first == 0xf0 && size && size < EXCLUSIVE_MAX && content[size - 1] == 0xf7) {
        *message = (Message){ first, content, size };
        return EVENT_MESSAGE;
    }
    return EVENT_SKIPPED;
}

/* The next message of all the tracks; f->us is then its time. False: no more, and f->us is the end of the song. */
static bool next_message(MidiFile *f, Message *message)
{
    Track *t;

    while ((t = next_track(f))) {
        uint64_t tick = t->tick;
        uint32_t tempo = f->tempo;
        EventKind kind = read_event(t, message, &tempo);

        if (kind == EVENT_WRONG) { /* the track ended with the event before */
            t->ended = true;
            continue;
        }
        advance_time(f, tick);
        f->tempo = tempo;
        if (kind == EVENT_END)
            t->ended = true;
        else
            read_time(t);
        if (kind == EVENT_MESSAGE)
            return true;
    }
    return false;
}

/* ---- Opening ---- */

/* f has its data, and is closed here after an error. */
static Error open_data(MidiFile *f, MidiFile **file, MidiFileInfo *info)
{
    const uint8_t *d = f->data;
    Error e = ERROR_SOUND_FORMAT;
    Message message;

    if (f->size < 14 || memcmp(d, "MThd", 4) || be32(d + 4) < 6 || be32(d + 4) > f->size - 8)
        goto failed;
    f->division = be16(d + 12);
    /* Kind 2 is several songs. With the top bit, the time is in parts of the frames of a film. */
    if (be16(d + 8) > 1 || !f->division || f->division & 0x8000)
        goto failed;
    f->track_count = find_tracks(f, NULL);
    if (!f->track_count || f->track_count > TRACKS_MAX)
        goto failed;

    f->tracks = malloc((size_t)f->track_count * sizeof *f->tracks);
    if (!f->tracks) {
        e = ERROR_NO_MEMORY;
        goto failed;
    }
    if (info) {
        go_to_start(f);
        while (next_message(f, &message))
            ;
        *info = (MidiFileInfo){ .tracks = f->track_count, .length_ms = now_ms(f) };
    }
    go_to_start(f);
    *file = f;
    return OK;

failed:
    midifile_close(f);
    return e;
}

Error midifile_open(const char *path, MidiFile **file, MidiFileInfo *info)
{
    Source source;

    *file = NULL;

    Error e = source_open(&source, path);

    if (e != OK)
        return e;

    MidiFile *f = calloc(1, sizeof *f);

    if (!f) {
        source_close(&source);
        return ERROR_NO_MEMORY;
    }
    e = source_load(&source, FILE_MAX, &f->loaded, &f->size);
    if (e != OK) {
        midifile_close(f);
        return e;
    }
    f->data = f->loaded;
    return open_data(f, file, info);
}

Error midifile_open_memory(const void *from, size_t size, MidiFile **file, MidiFileInfo *info)
{
    *file = NULL;
    if (!from)
        return ERROR_BAD_REQUEST;

    MidiFile *f = calloc(1, sizeof *f);

    if (!f)
        return ERROR_NO_MEMORY;
    f->data = from;
    f->size = size;
    return open_data(f, file, info);
}

void midifile_close(MidiFile *f)
{
    if (!f)
        return;
    free(f->exclusives);
    free(f->tracks);
    free(f->loaded);
    free(f);
}

/* ---- Reading ---- */

static Error give(MidiFile *f, const Message *message, uint32_t when_ms, MidiMessage *to)
{
    f->given[0] = message->first;
    memcpy(f->given + 1, message->rest, message->rest_size);
    *to = (MidiMessage){ .when_ms = when_ms, .bytes = f->given, .size = 1 + message->rest_size };
    return OK;
}

Error midifile_next(MidiFile *f, MidiMessage *message)
{
    Message next;

    if (f->exclusive_next < f->exclusive_count)
        return give(f, &f->exclusives[f->exclusive_next++], f->jump_ms, message);
    if (f->restored_next < f->restored_count) {
        const uint8_t *bytes = f->restored[f->restored_next++];

        next = (Message){ bytes[0], bytes + 1, message_data_size(bytes[0]) };
        return give(f, &next, f->jump_ms, message);
    }
    if (f->has_waiting) {
        f->has_waiting = false;
        return give(f, &f->waiting, now_ms(f), message);
    }
    if (next_message(f, &next))
        return give(f, &next, now_ms(f), message);
    *message = (MidiMessage){ 0 };
    return ERROR_STREAM_END;
}

/* ---- The jump ---- */

static void forget_channels(Channel *channels)
{
    for (int i = 0; i < CHANNELS; i++)
        channels[i] = (Channel){ -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
}

/* What a message does to its channel, as the synthesizer understands it: doc/internals/audio.md "MIDI messages". */
static void keep_control(Channel *c, uint8_t number, uint8_t value)
{
    switch (number) {
    case 0:
        c->bank = value;
        break;
    case 6:
        if (c->parameter_high == 0 && c->parameter_low == 0)
            c->bend_range = value;
        break;
    case 7:
        c->volume = value;
        break;
    case 11:
        c->expression = value;
        break;
    case 64:
        c->pedal = value;
        break;
    case 98: /* a parameter of a maker's, which isn't how far a bend goes */
    case 99:
        c->parameter_high = c->parameter_low = 127;
        break;
    case 100:
        c->parameter_low = value;
        break;
    case 101:
        c->parameter_high = value;
        break;
    case 121:
        c->expression = 127;
        c->pedal = 0;
        c->bend = 8192;
        c->parameter_high = c->parameter_low = 127;
        break;
    }
}

static void keep_message(Channel *channels, const Message *message)
{
    Channel *c = &channels[message->first & 15];
    const uint8_t *data = message->rest;

    switch (message->first & 0xf0) {
    case 0xb0:
        keep_control(c, data[0], data[1]);
        break;
    case 0xc0:
        c->instrument = data[0];
        c->instrument_bank = c->bank;
        break;
    case 0xe0:
        c->bend = data[1] << 7 | data[0];
        break;
    }
}

static bool keep_exclusive(MidiFile *f, Channel *channels, const Message *message)
{
    const uint8_t *data = message->rest;

    if (message->rest_size == 5 && data[0] == 0x7e && data[2] == 9 && data[3] == 1) { /* everything as at first */
        f->exclusive_count = 0;
        forget_channels(channels);
    }
    if (f->exclusive_count == f->exclusive_room) {
        size_t room = f->exclusive_room ? 2 * f->exclusive_room : 16;
        Message *larger = realloc(f->exclusives, room * sizeof *larger);

        if (!larger)
            return false;
        f->exclusives = larger;
        f->exclusive_room = room;
    }
    f->exclusives[f->exclusive_count++] = *message;
    return true;
}

static void restore(MidiFile *f, int first, int data, int more)
{
    uint8_t *to = f->restored[f->restored_count++];

    to[0] = (uint8_t)first;
    to[1] = (uint8_t)data;
    to[2] = (uint8_t)more;
}

/* A Bn message, if the value was set. */
static void restore_control(MidiFile *f, int channel, int number, int value)
{
    if (value >= 0)
        restore(f, 0xb0 | channel, number, value);
}

/* At most RESTORED_MAX messages. */
static void restore_channel(MidiFile *f, int channel, const Channel *c)
{
    if (c->instrument >= 0) {
        restore_control(f, channel, 0, c->instrument_bank);
        restore(f, 0xc0 | channel, c->instrument, 0);
    }
    if (c->instrument < 0 || c->bank != c->instrument_bank)
        restore_control(f, channel, 0, c->bank);
    restore_control(f, channel, 7, c->volume);
    restore_control(f, channel, 11, c->expression);
    restore_control(f, channel, 64, c->pedal);
    if (c->bend_range >= 0) {
        restore(f, 0xb0 | channel, 101, 0);
        restore(f, 0xb0 | channel, 100, 0);
        restore(f, 0xb0 | channel, 6, c->bend_range);
    }
    /* The parameter that was chosen last, for a Bn 6 that comes after the jump. */
    if (c->bend_range < 0 || c->parameter_high != 0 || c->parameter_low != 0) {
        restore_control(f, channel, 101, c->parameter_high);
        restore_control(f, channel, 100, c->parameter_low);
    }
    if (c->bend >= 0)
        restore(f, 0xe0 | channel, c->bend & 127, c->bend >> 7);
}

Error midifile_seek(MidiFile *f, uint32_t ms)
{
    Channel channels[CHANNELS];
    Message message;

    go_to_start(f);
    forget_channels(channels);
    while (next_message(f, &message)) {
        if (now_ms(f) >= ms) {
            f->waiting = message;
            f->has_waiting = true;
            break;
        }
        if (message.first != 0xf0) {
            keep_message(channels, &message);
        } else if (!keep_exclusive(f, channels, &message)) {
            go_to_start(f);
            return ERROR_NO_MEMORY;
        }
    }
    f->jump_ms = ms;
    for (int i = 0; i < CHANNELS; i++)
        restore_channel(f, i, &channels[i]);
    return OK;
}

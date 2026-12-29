/* The bytes of MIDI messages, as they come, to the notes of the synthesizer. */
#include "midi.h"

#include <string.h>

#include "instruments.h"
#include "log.h"
#include "platform.h"

#define DRUMS 9         /* the channel that MIDI calls 10 */
#define CABASA 69       /* the drum that the set lacks */
#define BANK_OURS 1
#define BEND_MIDDLE 8192
#define BEND_RANGE_MAX 24
#define NO_PARAMETER 127

#define EXCLUSIVE 0xf0
#define EXCLUSIVE_END 0xf7
#define AT_ANY_PLACE 0xf8 /* from here on, also in the middle of a message */

/* Our own instruments, after the F0. */
#define NON_COMMERCIAL 0x7d /* for whoever has no number of a maker */
#define OWN_HEADER 5        /* those 3, the kind and the number */
_Static_assert(MIDI_EXCLUSIVE_MAX == OWN_HEADER + 2 * sizeof(Instrument), "the longest that we take");
_Static_assert(MIDI_INSTRUMENT_SIZE == 1 + MIDI_EXCLUSIVE_MAX + 1, "with the F0 and the F7");

/* 512 * log2(127 / value), which is 40 * log10(127 / value) dB: of a velocity, volume or expression. */
static const uint16_t quietness[128] = {
    4096, 3578, 3066, 2767, 2554, 2389, 2255, 2141, 2042, 1955, 1877, 1807,
    1743, 1684, 1629, 1578, 1530, 1485, 1443, 1403, 1365, 1329, 1295, 1262,
    1231, 1201, 1172, 1144, 1117, 1091, 1066, 1042, 1018,  995,  973,  952,
     931,  911,  891,  872,  853,  835,  817,  800,  783,  766,  750,  734,
     719,  703,  689,  674,  660,  646,  632,  618,  605,  592,  579,  566,
     554,  542,  530,  518,  506,  495,  483,  472,  461,  451,  440,  430,
     419,  409,  399,  389,  379,  370,  360,  351,  341,  332,  323,  314,
     305,  297,  288,  279,  271,  263,  254,  246,  238,  230,  222,  214,
     207,  199,  191,  184,  177,  169,  162,  155,  148,  141,  134,  127,
     120,  113,  106,   99,   93,   86,   80,   73,   67,   61,   54,   48,
      42,   36,   30,   24,   18,   12,    6,    0,
};

struct MidiOwn {
    MidiOwn *next;
    uint8_t kind, number;
    Instrument instrument;
};

/* ---- Instruments ---- */

static MidiOwn *find_own(const Midi *midi, uint8_t kind, uint8_t number)
{
    for (MidiOwn *own = midi->own; own; own = own->next)
        if (own->kind == kind && own->number == number)
            return own;
    return NULL;
}

static void forget_own(Midi *midi)
{
    while (midi->own) {
        MidiOwn *own = midi->own;

        midi->own = own->next;
        mem_free(own);
    }
}

static bool can_play(const Instrument *instrument)
{
    if (instrument->kind & ~(INSTRUMENT_DOUBLE | INSTRUMENT_FIXED))
        return false;
    if ((instrument->kind & INSTRUMENT_FIXED) && instrument->note > 127)
        return false;
    for (int half = 0; half < 2; half++)
        for (int wave = 0; wave < 2; wave++)
            if (instrument->half[half].wave[wave] > WAVE_NOISE)
                return false;
    return true;
}

/* halves: each byte of the instrument, as its upper and then its lower 4 bits. */
static void take_own(Midi *midi, uint8_t kind, uint8_t number, const uint8_t *halves)
{
    Instrument instrument;
    uint8_t *bytes = (uint8_t *)&instrument;

    if (kind != MIDI_INSTRUMENT && kind != MIDI_DRUM)
        return;
    for (size_t i = 0; i < sizeof instrument; i++) {
        if (halves[2 * i] > 15 || halves[2 * i + 1] > 15)
            return;
        bytes[i] = (uint8_t)(halves[2 * i] << 4 | halves[2 * i + 1]);
    }
    if (!can_play(&instrument))
        return;

    MidiOwn *own = find_own(midi, kind, number);
    if (!own) {
        own = mem_alloc(sizeof *own);
        if (!own) {
            log_error("audio", "no memory for a program's own %s %d",
                      kind == MIDI_DRUM ? "drum" : "instrument", number);
            return;
        }
        *own = (MidiOwn){ .next = midi->own, .kind = kind, .number = number };
        midi->own = own;
    }
    own->instrument = instrument;
}

/* NULL: there is no such drum. */
static const Instrument *find_instrument(const Midi *midi, int channel, uint8_t key)
{
    const MidiChannel *c = &midi->channel[channel];
    const MidiOwn *own;

    if (channel == DRUMS) {
        own = find_own(midi, MIDI_DRUM, key);
        if (own)
            return &own->instrument;
        if (key == CABASA)
            return &our_cabasa;
        return key >= DRUM_FIRST && key <= DRUM_LAST ? &midi_drums[key - DRUM_FIRST] : NULL;
    }
    if (c->ours)
        return &our_instruments[c->program < OUR_INSTRUMENTS ? c->program : 0];
    own = find_own(midi, MIDI_INSTRUMENT, c->program);
    return own ? &own->instrument : &midi_instruments[c->program];
}

/* ---- Channels ---- */

static void reset_controls(MidiChannel *c)
{
    c->bend = BEND_MIDDLE;
    c->expression = 127;
    c->pedal = false;
    c->parameter[0] = c->parameter[1] = NO_PARAMETER;
}

static void reset_channels(Midi *midi)
{
    memset(midi->channel, 0, sizeof midi->channel);
    for (int i = 0; i < 16; i++) {
        midi->channel[i].volume = 100;
        midi->channel[i].bend_range = 2;
        reset_controls(&midi->channel[i]);
    }
}

static int bend_of(const Midi *midi, int channel)
{
    const MidiChannel *c = &midi->channel[channel];

    if (channel == DRUMS)
        return 0;
    return (c->bend - BEND_MIDDLE) * c->bend_range * BEND_SEMITONE / BEND_MIDDLE;
}

static unsigned channel_quietness(const MidiChannel *c)
{
    return quietness[c->volume] + quietness[c->expression];
}

/* The channel's values changed: also for the notes that sound. */
static void update_notes(const Midi *midi, Synth *synth, int channel)
{
    synth_set_bend(synth, midi, channel, bend_of(midi, channel));
    synth_set_quietness(synth, midi, channel, channel_quietness(&midi->channel[channel]));
}

/* ---- Notes ---- */

static void let_go(Midi *midi, Synth *synth, int channel, uint8_t key)
{
    MidiChannel *c = &midi->channel[channel];

    if (c->pedal)
        c->waiting[key / 32] |= 1u << key % 32;
    else
        synth_let_go(synth, midi, channel, key);
}

static void let_all_go(Midi *midi, Synth *synth, int channel)
{
    MidiChannel *c = &midi->channel[channel];

    if (c->pedal)
        memset(c->waiting, 0xff, sizeof c->waiting); /* of a key that doesn't sound: no harm */
    else
        synth_let_go(synth, midi, channel, SYNTH_ALL);
}

static void set_pedal(Midi *midi, Synth *synth, int channel, bool down)
{
    MidiChannel *c = &midi->channel[channel];

    c->pedal = down;
    if (down)
        return;
    for (int key = 0; key < 128; key++)
        if (c->waiting[key / 32] >> key % 32 & 1)
            synth_let_go(synth, midi, channel, key);
    memset(c->waiting, 0, sizeof c->waiting);
}

static void start_note(Midi *midi, Synth *synth, int channel, uint8_t key, uint8_t velocity)
{
    MidiChannel *c = &midi->channel[channel];
    const Instrument *instrument = find_instrument(midi, channel, key);

    if (!instrument)
        return;
    /* The one that only the pedal holds ends now, as on a piano, whose string is struck again. Later
     * the synthesizer couldn't tell it from the new one, which the key holds. */
    if (c->waiting[key / 32] >> key % 32 & 1) {
        c->waiting[key / 32] &= ~(1u << key % 32);
        synth_let_go(synth, midi, channel, key);
    }

    const Note note = { .owner = midi, .channel = (uint8_t)channel, .key = key,
                        .instrument = instrument, .quietness = quietness[velocity],
                        .channel_quietness = channel_quietness(c), .bend = bend_of(midi, channel) };
    synth_start(synth, &note);
}

/* ---- Messages ---- */

static void take_control(Midi *midi, Synth *synth, int channel, uint8_t number, uint8_t value)
{
    MidiChannel *c = &midi->channel[channel];

    switch (number) {
    case 0:
        c->next_ours = value == BANK_OURS;
        break;
    case 6:
        if (c->parameter[0] == 0 && c->parameter[1] == 0) {
            c->bend_range = value < BEND_RANGE_MAX ? value : BEND_RANGE_MAX;
            update_notes(midi, synth, channel);
        }
        break;
    case 7:
        c->volume = value;
        update_notes(midi, synth, channel);
        break;
    case 11:
        c->expression = value;
        update_notes(midi, synth, channel);
        break;
    case 64:
        set_pedal(midi, synth, channel, value >= 64);
        break;
    case 98: /* the parameters of the makers: the next 6 isn't how far a bend goes */
    case 99:
        c->parameter[0] = c->parameter[1] = NO_PARAMETER;
        break;
    case 100:
    case 101:
        c->parameter[number - 100] = value;
        break;
    case 120:
        synth_stop(synth, midi, channel);
        break;
    case 121:
        set_pedal(midi, synth, channel, false);
        reset_controls(c);
        update_notes(midi, synth, channel);
        break;
    case 123: /* the others also change how a channel plays, which we don't have */
    case 124:
    case 125:
    case 126:
    case 127:
        let_all_go(midi, synth, channel);
        break;
    }
}

static size_t data_size(uint8_t status)
{
    uint8_t type = status & 0xf0;

    return type == 0xc0 || type == 0xd0 ? 1 : 2;
}

static void take_message(Midi *midi, Synth *synth)
{
    int channel = midi->status & 15;
    MidiChannel *c = &midi->channel[channel];
    const uint8_t *data = midi->data;

    switch (midi->status & 0xf0) {
    case 0x80:
        let_go(midi, synth, channel, data[0]);
        break;
    case 0x90:
        if (data[1] == 0)
            let_go(midi, synth, channel, data[0]);
        else
            start_note(midi, synth, channel, data[0], data[1]);
        break;
    case 0xb0:
        take_control(midi, synth, channel, data[0], data[1]);
        break;
    case 0xc0:
        c->program = data[0];
        c->ours = c->next_ours;
        break;
    case 0xe0:
        c->bend = (uint16_t)(data[1] << 7 | data[0]);
        update_notes(midi, synth, channel);
        break;
    }
}

/* What was between F0 and F7. */
static void take_exclusive(Midi *midi, Synth *synth)
{
    const uint8_t *data = midi->data;

    if (midi->size == 4 && data[0] == 0x7e && data[2] == 9 && data[3] == 1) {
        synth_stop(synth, midi, SYNTH_ALL);
        forget_own(midi);
        reset_channels(midi);
    } else if (midi->size == MIDI_EXCLUSIVE_MAX && data[0] == NON_COMMERCIAL && data[1] == '2' &&
               data[2] == 'H') {
        take_own(midi, data[3], data[4], data + OWN_HEADER);
    }
}

static void take_byte(Midi *midi, Synth *synth, uint8_t byte)
{
    if (byte >= AT_ANY_PLACE)
        return;
    if (byte >= 0x80) {
        if (byte == EXCLUSIVE_END && midi->status == EXCLUSIVE)
            take_exclusive(midi, synth);
        /* 0 for F1 to F7: what follows them is skipped. */
        midi->status = byte <= EXCLUSIVE ? byte : 0;
        midi->size = 0;
        return;
    }
    if (midi->status == 0)
        return;
    if (midi->size < MIDI_EXCLUSIVE_MAX)
        midi->data[midi->size] = byte;
    if (midi->size <= MIDI_EXCLUSIVE_MAX) /* one more: too long */
        midi->size++;
    if (midi->status != EXCLUSIVE && midi->size == data_size(midi->status)) {
        take_message(midi, synth);
        midi->size = 0; /* and the status stays, for a message without its first byte */
    }
}

/* ---- The functions of midi.h ---- */

void midi_init(Midi *midi)
{
    memset(midi, 0, sizeof *midi);
    reset_channels(midi);
}

void midi_take(Midi *midi, Synth *synth, const void *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++)
        take_byte(midi, synth, ((const uint8_t *)bytes)[i]);
}

void midi_end(Midi *midi, Synth *synth)
{
    synth_let_go(synth, midi, SYNTH_ALL, SYNTH_ALL);
    forget_own(midi);
}

void instrument_to_midi(uint8_t kind, uint8_t number, const Instrument *instrument,
                        uint8_t to[MIDI_INSTRUMENT_SIZE])
{
    const uint8_t header[1 + OWN_HEADER] = { EXCLUSIVE, NON_COMMERCIAL, '2', 'H', kind, number };
    const uint8_t *bytes = (const uint8_t *)instrument;

    memcpy(to, header, sizeof header);
    to += sizeof header;
    for (size_t i = 0; i < sizeof *instrument; i++) {
        *to++ = bytes[i] >> 4;
        *to++ = bytes[i] & 15;
    }
    *to = EXCLUSIVE_END;
}

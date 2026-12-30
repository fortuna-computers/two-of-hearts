/* Loudness is kept as "quietness", the logarithm of what is missing: the level, the envelope and
 * the tremolo are only added up. For each block, the table `power` makes of the sum the number that
 * the samples are multiplied by. */
#include "synth.h"

#include <stdbool.h>
#include <string.h>

#include "synth-tables.h"

_Static_assert(sizeof(Instrument) == 27, "the bytes of an instrument have no gaps");

/* Envelopes, tremolo and vibrato move once in so many samples. */
#define BLOCK 8

#define FADE_BLOCKS(rate) ((rate) / 1000 / BLOCK) /* 1 ms */

/* A wave's output, from -32768 to 32768, becomes at most WAVE_LOUDEST. */
#define LOUDNESS_SHIFT 3
_Static_assert(32768 >> LOUDNESS_SHIFT == WAVE_LOUDEST, "a wave at its loudest");

/* Envelopes are a quietness with 16 more bits. */
#define ENVELOPE(quietness) ((uint32_t)(quietness) << 16)
#define ENVELOPE_SILENT ENVELOPE(QUIETNESS_SILENT)

/* Pitches are in 1/256 of a semitone, from MIDI's note 0. */
#define SEMITONE 256
#define OCTAVE (12 * SEMITONE)
/* The highest: half of its frequency is already over half of any rate. A of 56,320 Hz. */
#define PITCH_TOP (153 * SEMITONE)
#define PITCH_TOP_HZ 56320
/* 48.6 Hz: from here on "quieter when high" counts. */
#define PITCH_QUIETER 7901

/* The points of a period in memory. */
#define PERIOD_BITS 10
#define PERIOD (1 << PERIOD_BITS)
#define SHAPES 8 /* without the noise */

#define RATES 64
#define NEVER 0

typedef enum { ATTACK, DECAY, SUSTAIN, RELEASE } Stage;

typedef struct {
    int32_t value; /* that is being held */
    uint32_t at;   /* for which 1/16 of the period */
} Noise;

typedef struct {
    uint32_t phase; /* a whole period is 2^32 */
    uint32_t step;  /* for each sample; 0: too high, silent */
    uint32_t quietness; /* all but the envelope and the tremolo */
    uint32_t envelope;
    uint32_t attack_keep; /* what stays of the missing part each time, of 2^32; or NEVER */
    uint32_t decay, release; /* added each time */
    uint32_t sustain;
    const int16_t *period; /* NULL: noise */
    Noise noise;
    /* For the present block: */
    uint32_t step_now;
    int32_t loudness; /* 32768 is the loudest */
    uint8_t stage;   /* Stage */
    uint8_t flags, level;
    bool heard;
} Wave;

typedef struct {
    bool used, held;
    bool second; /* the second half of a double note */
    uint8_t channel, key;
    bool added;
    uint32_t feedback; /* what the last two samples of the first wave are multiplied by */
    int32_t before[2]; /* those two */
    const void *owner;
    uint32_t number; /* of the note: a lower one is older. Both halves have the same */
    int pitch;       /* without the bend */
    int bend;
    unsigned note_quietness, channel_quietness;
    int32_t last; /* what was heard at the end of the last block */
    Wave wave[2];
} Voice;

struct Synth {
    unsigned rate, voice_count;
    uint32_t last_number;
    uint32_t attack_keep[RATES], fall[RATES];
    uint32_t tremolo_phase, tremolo_step, vibrato_phase, vibrato_step;
    uint32_t random;
    /* What was heard of the voices that were taken: it goes to 0 in a straight line. */
    int32_t fade_step;
    unsigned fade_left;
    int32_t block[BLOCK]; /* the last samples of it weren't asked for yet */
    unsigned block_left;
    int16_t periods[SHAPES][PERIOD];
    Voice voice[];
};

/* ---- Rates and pitches ---- */

/* The envelope rates 4 to 7, by the times of rate 4; 4 more are twice as fast. */
static void make_rates(Synth *s)
{
    /* The attack takes 2,826 ms. It stops where 1/512 of the way is missing, after
     * ln(513) = 6.2403 times 1/e. */
    uint64_t attack = 62403ull * 1000 * BLOCK * (1ull << 32) / 10000 / 2826 / s->rate;
    uint64_t fall = (uint64_t)ENVELOPE_SILENT * 1000 * BLOCK / 39281 * 256 / s->rate;

    for (unsigned rate = 0; rate < RATES; rate++) {
        if (rate < 4) {
            s->attack_keep[rate] = NEVER;
            s->fall[rate] = NEVER;
        } else if (rate < 8) {
            uint64_t part = attack * rate / 4;
            /* e^-part */
            s->attack_keep[rate] = (uint32_t)((1ull << 32) - part + (part * part >> 33));
            s->fall[rate] = (uint32_t)(fall * rate / 4 / 256);
        } else {
            uint64_t keep = s->attack_keep[rate - 4];
            s->attack_keep[rate] = (uint32_t)(keep * keep >> 32);
            s->fall[rate] = (uint32_t)(fall * (4 + rate % 4) / 4 << (rate / 4 - 1) >> 8);
        }
    }
}

/* From the 4 bits in the instrument. */
static unsigned envelope_rate(unsigned number, unsigned faster)
{
    unsigned rate = 4 * number + faster;

    if (number == 0)
        return 0;
    return rate < RATES ? rate : RATES - 1;
}

/* How far the phase goes in a sample, or 0 if that is over half a period. */
static uint32_t phase_step(const Synth *s, int pitch, unsigned multiple)
{
    static const uint8_t twice[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };

    if (pitch > PITCH_TOP)
        return 0;

    unsigned below = (unsigned)(PITCH_TOP - pitch);
    unsigned part = below % OCTAVE, at = part / 12, between = part % 12;
    uint32_t next = at < 255 ? power[at + 1] : power[0] / 2;
    uint64_t factor = power[at] * 12 - (power[at] - next) * between; /* 12 * 32768 is 1 */
    uint64_t top = ((uint64_t)PITCH_TOP_HZ << 32) / s->rate;
    uint64_t step = (top * factor / (12 * 32768) * twice[multiple] / 2) >> (below / OCTAVE);

    return step > 1ull << 31 ? 0 : (uint32_t)step;
}

/* After any change of the pitch or the loudness. */
static void tune(const Synth *s, Voice *v)
{
    static const uint16_t for_octave[4] = { 0, 128, 64, 256 }; /* 0, 3, 1.5, 6 dB */
    int pitch = v->pitch + v->bend;
    int above = pitch > PITCH_QUIETER ? pitch - PITCH_QUIETER : 0;

    for (int i = 0; i < 2; i++) {
        Wave *w = &v->wave[i];

        w->step = phase_step(s, pitch, w->flags & 15);
        w->quietness = (w->level & 63) * 32u + for_octave[w->level >> 6] * (unsigned)above / OCTAVE;
        if (w->heard)
            w->quietness += v->note_quietness + v->channel_quietness;
    }
}

/* ---- Voices ---- */

static bool is_of(const Voice *v, const void *owner, int channel)
{
    return v->used && v->owner == owner && (channel == SYNTH_ALL || v->channel == channel);
}

static const Voice *other_half(const Synth *s, const Voice *v)
{
    for (unsigned i = 0; i < s->voice_count; i++)
        if (&s->voice[i] != v && s->voice[i].used && s->voice[i].number == v->number)
            return &s->voice[i];
    return NULL;
}

/* Ends it at once. A jump to 0 would click, so what was heard last fades. */
static void take(Synth *s, Voice *v)
{
    int32_t fading = s->fade_step * (int32_t)s->fade_left + v->last;

    s->fade_left = FADE_BLOCKS(s->rate) * BLOCK;
    s->fade_step = fading / (int32_t)s->fade_left;
    v->used = false;
}

/* For a note with this number, which itself loses nothing. NULL: all are its own. */
static Voice *find_voice(Synth *s, uint32_t number)
{
    Voice *half = NULL, *let_go = NULL, *any = NULL;

    for (unsigned i = 0; i < s->voice_count; i++) {
        Voice *v = &s->voice[i];

        if (!v->used)
            return v;
        if (v->number == number)
            continue;
        if (v->second && (!half || v->number < half->number) && other_half(s, v))
            half = v;
        if (!v->held && (!let_go || v->number < let_go->number))
            let_go = v;
        if (!any || v->number < any->number)
            any = v;
    }

    Voice *taken = half ? half : let_go ? let_go : any;
    if (taken)
        take(s, taken);
    return taken;
}

static void start_wave(const Synth *s, Wave *w, const Half *half, int i, unsigned key_part)
{
    unsigned flags = half->flags[i];
    unsigned faster = flags & WAVE_FASTER_WHEN_HIGH ? key_part : key_part / 4;
    unsigned attack = half->attack_decay[i] >> 4;
    unsigned sustain = half->sustain_release[i] >> 4;

    *w = (Wave){
        .envelope = ENVELOPE_SILENT,
        .attack_keep = s->attack_keep[envelope_rate(attack, faster)],
        .decay = s->fall[envelope_rate(half->attack_decay[i] & 15, faster)],
        .release = s->fall[envelope_rate(half->sustain_release[i] & 15, faster)],
        .sustain = ENVELOPE((sustain == 15 ? 31 : sustain) * 128),
        .stage = ATTACK,
        .flags = (uint8_t)flags,
        .level = half->level[i],
        .period = half->wave[i] == WAVE_NOISE ? NULL
                                              : s->periods[half->wave[i] < SHAPES ? half->wave[i] : 0],
        .heard = i == 1 || (half->feedback & WAVES_ADDED),
    };
    if (attack == 15) {
        w->envelope = 0;
        w->stage = DECAY;
    }
}

static void start_half(Synth *s, const Note *note, bool second)
{
    const Instrument *instrument = note->instrument;
    const Half *half = &instrument->half[second];
    Voice *v = find_voice(s, s->last_number);

    if (!v)
        return;

    int key = (instrument->kind & INSTRUMENT_FIXED ? instrument->note : note->key) + half->offset;
    /* Two for each octave, and one more from G up. C4, 60, is in octave 4. */
    /* At the loudest: 7 is 2 periods, 1 is 1/32. */
    unsigned feedback = half->feedback >> 1 & 7;
    int key_part = key < 12 ? 0 : (key / 12 - 1) * 2 + (key % 12 >= 7);

    *v = (Voice){
        .used = true,
        .held = true,
        .second = second,
        .channel = note->channel,
        .key = note->key,
        .feedback = feedback ? 1u << (10 + feedback) : 0,
        .added = half->feedback & WAVES_ADDED,
        .owner = note->owner,
        .number = s->last_number,
        .pitch = key * SEMITONE + (second ? (instrument->tune - TUNE_NONE) * (SEMITONE / 64) : 0),
        .bend = note->bend,
        .note_quietness = note->quietness,
        .channel_quietness = note->channel_quietness,
    };
    for (int i = 0; i < 2; i++)
        start_wave(s, &v->wave[i], half, i, key_part < 15 ? (unsigned)key_part : 15);
    tune(s, v);
}

void synth_start(Synth *s, const Note *note)
{
    s->last_number++;
    start_half(s, note, false);
    if (note->instrument->kind & INSTRUMENT_DOUBLE)
        start_half(s, note, true);
}

void synth_let_go(Synth *s, const void *owner, int channel, int key)
{
    for (unsigned i = 0; i < s->voice_count; i++) {
        Voice *v = &s->voice[i];

        if (!is_of(v, owner, channel) || (key != SYNTH_ALL && v->key != key))
            continue;
        v->held = false;
        v->wave[0].stage = RELEASE;
        v->wave[1].stage = RELEASE;
    }
}

void synth_stop(Synth *s, const void *owner, int channel)
{
    for (unsigned i = 0; i < s->voice_count; i++)
        if (is_of(&s->voice[i], owner, channel))
            take(s, &s->voice[i]);
}

static bool never_ends(const Wave *w)
{
    return w->heard && w->release == NEVER && w->envelope < ENVELOPE_SILENT;
}

void synth_leave(Synth *s, const void *owner)
{
    synth_let_go(s, owner, SYNTH_ALL, SYNTH_ALL);
    for (unsigned i = 0; i < s->voice_count; i++) {
        Voice *v = &s->voice[i];

        if (!is_of(v, owner, SYNTH_ALL))
            continue;
        v->owner = NULL;
        if (never_ends(&v->wave[0]) || never_ends(&v->wave[1]))
            take(s, v);
    }
}

void synth_set_quietness(Synth *s, const void *owner, int channel, unsigned channel_quietness)
{
    for (unsigned i = 0; i < s->voice_count; i++) {
        Voice *v = &s->voice[i];

        if (is_of(v, owner, channel)) {
            v->channel_quietness = channel_quietness;
            tune(s, v);
        }
    }
}

void synth_set_bend(Synth *s, const void *owner, int channel, int bend)
{
    for (unsigned i = 0; i < s->voice_count; i++) {
        Voice *v = &s->voice[i];

        if (is_of(v, owner, channel)) {
            v->bend = bend;
            tune(s, v);
        }
    }
}

unsigned synth_notes(const Synth *s)
{
    unsigned count = 0;

    for (unsigned i = 0; i < s->voice_count; i++) {
        const Voice *v = &s->voice[i];

        if (v->used && !(v->second && other_half(s, v)))
            count++;
    }
    return count;
}

/* ---- Envelopes ---- */

static void fall(Wave *w, uint32_t step, uint32_t end)
{
    w->envelope = end - w->envelope > step ? w->envelope + step : end;
}

static void move_envelope(Wave *w)
{
    /* The attack goes towards a point a little louder than the loudest, or it would never end. */
    const uint32_t beyond = ENVELOPE_SILENT / 512;

    switch ((Stage)w->stage) {
    case ATTACK:
        if (w->attack_keep == NEVER)
            break;
        uint32_t missing = (uint32_t)((uint64_t)(w->envelope + beyond) * w->attack_keep >> 32);
        if (missing > beyond) {
            w->envelope = missing - beyond;
        } else {
            w->envelope = 0;
            w->stage = DECAY;
        }
        break;
    case DECAY:
        fall(w, w->decay, w->sustain);
        if (w->envelope == w->sustain)
            w->stage = SUSTAIN;
        break;
    case SUSTAIN:
        if (!(w->flags & WAVE_HOLDS))
            fall(w, w->release, ENVELOPE_SILENT);
        break;
    case RELEASE:
        fall(w, w->release, ENVELOPE_SILENT);
        break;
    }
}

/* Will nothing more be heard of it? */
static bool has_ended(const Wave *w, bool held)
{
    if (!w->heard)
        return true;
    if (w->envelope < ENVELOPE_SILENT || (held && (w->flags & WAVE_HOLDS)))
        return false;
    return w->stage != ATTACK || w->attack_keep == NEVER;
}

/* ---- Samples ---- */

static int32_t to_sample(uint32_t quietness, bool negative)
{
    int32_t sample = power[quietness % 256] >> (quietness / 256);

    return negative ? -sample : sample;
}

static int32_t sine_sample(unsigned at, bool negative)
{
    return to_sample(sine_quietness[(at & 256 ? ~at : at) & 255], negative);
}

/* at: 0 to PERIOD - 1. */
static int32_t shape_sample(unsigned shape, unsigned at)
{
    bool second_half = at & 512;

    switch (shape) {
    default: /* a sine */
        return sine_sample(at, second_half);
    case 1: /* only its positive half */
        return second_half ? 0 : sine_sample(at, false);
    case 2: /* both halves positive */
        return sine_sample(at, false);
    case 3: /* the first quarter of each half */
        return at & 256 ? 0 : sine_sample(at, false);
    case 4: /* a sine in half of the time, then silence */
        return second_half ? 0 : sine_sample(at * 2, at & 256);
    case 5: /* the same, positive */
        return second_half ? 0 : sine_sample(at * 2, false);
    case 6: /* a square */
        return to_sample(0, second_half);
    case 7: /* falls as an exponential, and the same backwards, negative */
        return to_sample(((second_half ? ~at : at) & 511) * 8, second_half);
    }
}

static void make_periods(Synth *s)
{
    for (unsigned shape = 0; shape < SHAPES; shape++)
        for (unsigned at = 0; at < PERIOD; at++) {
            int32_t sample = shape_sample(shape, at);
            s->periods[shape][at] = (int16_t)(sample > INT16_MAX ? INT16_MAX : sample);
        }
}

#define INLINE static inline __attribute__((always_inline))

/* Another value for each 1/16 of the period, from -32768 to 32767, all as likely. From a shift
 * register, Marsaglia's xorshift. */
INLINE int32_t noise_sample(Noise *n, uint32_t *random, uint32_t phase)
{
    if (phase >> 28 != n->at) {
        uint32_t r = *random;

        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        *random = r;
        n->at = phase >> 28;
        n->value = (int32_t)r >> 16;
    }
    return n->value;
}

/* Moves all but the phase of a wave to the next block. */
static void prepare(Wave *w, uint32_t tremolo, int32_t vibrato)
{
    move_envelope(w);

    uint32_t quietness = w->quietness + (w->envelope >> 16);
    if (w->flags & WAVE_TREMOLO)
        quietness += tremolo;
    w->loudness = w->step == 0 || quietness >= QUIETNESS_SILENT ? 0 : to_sample(quietness, false);
    w->step_now = w->step;
    if (w->flags & WAVE_VIBRATO)
        w->step_now += (uint32_t)((int64_t)w->step * vibrato >> 16);
}

/* Adds a block of a voice. added and noise are constants for the compiler, which makes
 * a loop of its own for each kind of voice: this is where the time goes. A loop for each place of the
 * noise was slower on the Nano. */
INLINE void run_waves(Synth *s, Voice *v, int32_t *out, bool added, bool noise)
{
    Wave *first = &v->wave[0], *second = &v->wave[1];
    const int16_t *first_period = first->period, *second_period = second->period;
    uint32_t first_phase = first->phase, second_phase = second->phase;
    uint32_t first_step = first->step_now, second_step = second->step_now;
    int32_t first_loudness = first->loudness, second_loudness = second->loudness;
    int32_t last = v->before[0], before = v->before[1];
    uint32_t feedback = v->feedback;
    int32_t heard = 0;
    /* Copies, which the compiler keeps in registers. */
    Noise first_noise = first->noise, second_noise = second->noise;
    uint32_t random = s->random;

    for (int i = 0; i < BLOCK; i++) {
        uint32_t phase = first_phase + (uint32_t)(last + before) * feedback;
        int32_t height = noise && !first_period ? noise_sample(&first_noise, &random, phase)
                                                : first_period[phase >> (32 - PERIOD_BITS)];

        before = last;
        last = height * first_loudness >> 15;

        phase = second_phase;
        if (!added)
            phase += (uint32_t)last << 19; /* 32768 is 4 periods */
        height = noise && !second_period ? noise_sample(&second_noise, &random, phase)
                                         : second_period[phase >> (32 - PERIOD_BITS)];
        heard = height * second_loudness >> 15;
        if (added)
            heard += last;
        out[i] += heard;
        first_phase += first_step;
        second_phase += second_step;
    }
    first->phase = first_phase;
    second->phase = second_phase;
    v->before[0] = last;
    v->before[1] = before;
    v->last = heard;
    if (noise) {
        first->noise = first_noise;
        second->noise = second_noise;
        s->random = random;
    }
}

static void run_voice(Synth *s, Voice *v, uint32_t tremolo, int32_t vibrato, int32_t *out)
{
    prepare(&v->wave[0], tremolo, vibrato);
    prepare(&v->wave[1], tremolo, vibrato);
    if (!v->wave[0].period || !v->wave[1].period)
        run_waves(s, v, out, v->added, true);
    else if (v->added)
        run_waves(s, v, out, true, false);
    else
        run_waves(s, v, out, false, false);
    if (has_ended(&v->wave[0], v->held) && has_ended(&v->wave[1], v->held))
        v->used = false;
}

/* From 0 to 65535 and back. */
static int32_t triangle(uint32_t phase)
{
    return (int32_t)((phase >> 31 ? ~phase : phase) >> 15);
}

static void run_block(Synth *s)
{
    uint32_t tremolo = (uint32_t)triangle(s->tremolo_phase) * 43 >> 16;       /* to 1 dB */
    int32_t vibrato = (triangle(s->vibrato_phase) - 32768) * 265 / 32768; /* 7 cents, of 65536 */

    s->tremolo_phase += s->tremolo_step;
    s->vibrato_phase += s->vibrato_step;
    memset(s->block, 0, sizeof s->block);
    for (unsigned i = 0; i < s->voice_count; i++)
        if (s->voice[i].used)
            run_voice(s, &s->voice[i], tremolo, vibrato, s->block);
    for (int i = 0; i < BLOCK && s->fade_left > 0; i++)
        s->block[i] += s->fade_step * (int32_t)--s->fade_left;
    s->block_left = BLOCK;
}

void synth_add(Synth *s, int32_t *samples, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        if (s->block_left == 0)
            run_block(s);
        /* Rounded, or quiet notes would lean to one side. */
        samples[i] += (s->block[BLOCK - s->block_left--] + (1 << LOUDNESS_SHIFT) / 2) >> LOUDNESS_SHIFT;
    }
}

/* ---- The beginning ---- */

size_t synth_size(unsigned voices)
{
    return sizeof(Synth) + voices * sizeof(Voice);
}

Synth *synth_init(void *memory, unsigned voices, unsigned rate)
{
    Synth *s = memory;

    memset(s, 0, synth_size(voices));
    s->rate = rate;
    s->voice_count = voices;
    s->random = 1;
    s->tremolo_step = (uint32_t)((37ull << 32) * BLOCK / 10 / rate); /* 3.7 Hz */
    s->vibrato_step = (uint32_t)((61ull << 32) * BLOCK / 10 / rate); /* 6.1 Hz */
    make_rates(s);
    make_periods(s);
    return s;
}

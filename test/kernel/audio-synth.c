/* The synthesizer, by the samples it gives. */
#include "audio/synth.h"

#include <stdlib.h>

#include "kernel.h"
#include "platform_limits.h"
#include "test.h"

#define RATE 48000
#define PI 3.14159265358979

#define VOICES 32
#define SAMPLES_MAX 48000

static Synth *synth;
static int32_t *samples;
static const char mine, yours; /* two owners */

/* ---- Mathematics: the kernel has no libm ---- */

static double sine(double periods)
{
    double x = periods - (double)(int64_t)periods, sum = 0;

    x = (x > 0.5 ? x - 1 : x) * 2 * PI;
    double term = x;
    for (int i = 1; i < 24; i += 2) {
        sum += term;
        term *= -x * x / ((i + 1) * (i + 2));
    }
    return sum;
}

static double power_of_2(double x)
{
    double result = 1, term = 1, sum = 0;

    for (; x < 0; x++)
        result /= 2;
    for (; x >= 1; x--)
        result *= 2;
    for (int i = 1; i < 20; i++) {
        sum += term;
        term *= x * 0.693147180559945 / i;
    }
    return result * sum;
}

/* How many times as loud. */
static double from_db(double db)
{
    return power_of_2(db / 6.0205999);
}

static double root(double x)
{
    double guess = x > 1 ? x : 1;

    for (int i = 0; i < 60; i++)
        guess = (guess + x / guess) / 2;
    return guess;
}

static bool near(double value, double expected, double part)
{
    double difference = value > expected ? value - expected : expected - value;
    double limit = expected * part;

    if (difference <= (limit > 0 ? limit : -limit))
        return true;

    char text[80];
    snprintf(text, sizeof text, "%d thousandths, not %d\n", (int)(value * 1000), (int)(expected * 1000));
    test_print(text);
    return false;
}

/* ---- Playing ---- */

/* A pure sine at the loudest, from the first sample until it is let go, and then gone at once. */
static Instrument pure(void)
{
    return (Instrument){ .tune = TUNE_NONE,
                         .half[0] = { .flags = { 1 | WAVE_HOLDS, 1 | WAVE_HOLDS },
                                      .level = { 63, 0 },
                                      .attack_decay = { 0x00, 0xf0 },
                                      .sustain_release = { 0x0f, 0x0f } } };
}

static void begin(void)
{
    synth_init(synth, VOICES, RATE);
}

static void start_on(const void *owner, int channel, const Instrument *instrument, int key)
{
    const Note note = { .owner = owner, .channel = (uint8_t)channel, .key = (uint8_t)key,
                        .instrument = instrument };

    synth_start(synth, &note);
}

static void start(const Instrument *instrument, int key)
{
    start_on(&mine, 0, instrument, key);
}

static void listen(unsigned count)
{
    memset(samples, 0, count * sizeof *samples);
    synth_add(synth, samples, count);
}

static void skip(unsigned count)
{
    while (count > 0) {
        unsigned now = count < SAMPLES_MAX ? count : SAMPLES_MAX;
        listen(now);
        count -= now;
    }
}

/* The frequency, by where the first and last crossings upwards are. */
static double frequency(unsigned count)
{
    double first = -1, last = -1;
    int crossings = 0;

    for (unsigned i = 1; i < count; i++) {
        int32_t a = samples[i - 1], b = samples[i];
        if (a >= 0 || b < 0)
            continue;
        last = i - 1 + (double)-a / (b - a);
        if (first < 0)
            first = last;
        crossings++;
    }
    return crossings < 2 ? 0 : (crossings - 1) * (double)RATE / (last - first);
}

static int32_t loudest(unsigned from, unsigned to)
{
    int32_t found = 0;

    for (unsigned i = from; i < to; i++)
        if (abs(samples[i]) > found)
            found = abs(samples[i]);
    return found;
}

/* The amplitude of one frequency in the samples: a sine at WAVE_LOUDEST gives that. */
static double amount_of(double hz, unsigned count)
{
    double a = 0, b = 0;

    for (unsigned i = 0; i < count; i++) {
        double at = hz * i / RATE;
        a += samples[i] * sine(at);
        b += samples[i] * sine(at + 0.25);
    }
    return root(a * a + b * b) * 2 / count;
}

static double pitch_of(const Instrument *instrument, int key, int bend)
{
    const Note note = { .owner = &mine, .key = (uint8_t)key, .instrument = instrument, .bend = bend };

    begin();
    synth_start(synth, &note);
    listen(SAMPLES_MAX / 2);
    return frequency(SAMPLES_MAX / 2);
}

/* ---- Pitch ---- */

static void check_pitch(void)
{
    static const double multiples[16] = { 0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15 };
    Instrument i = pure();

    CHECK(near(pitch_of(&i, 21, 0), 27.5, 0.0005));
    CHECK(near(pitch_of(&i, 69, 0), 440, 0.0005));
    CHECK(near(pitch_of(&i, 108, 0), 4186.01, 0.0005));
    CHECK(near(pitch_of(&i, 60, 0), 261.626, 0.0005));

    for (int m = 0; m < 16; m++) {
        i.half[0].flags[1] = (uint8_t)(m | WAVE_HOLDS);
        CHECK(near(pitch_of(&i, 69, 0), 440 * multiples[m], 0.0005));
    }

    i = pure();
    i.half[0].offset = -12;
    CHECK(near(pitch_of(&i, 69, 0), 220, 0.0005));
    i.half[0].offset = 7;
    CHECK(near(pitch_of(&i, 69, 0), 440 * power_of_2(7 / 12.0), 0.0005));

    i = pure();
    CHECK(near(pitch_of(&i, 69, 2 * BEND_SEMITONE), 440 * power_of_2(2 / 12.0), 0.0005));
    CHECK(near(pitch_of(&i, 69, -BEND_SEMITONE / 4), 440 * power_of_2(-0.25 / 12), 0.0005));
    begin();
    start(&i, 69);
    synth_set_bend(synth, &mine, 0, BEND_SEMITONE);
    synth_set_bend(synth, &mine, 1, 5 * BEND_SEMITONE); /* not this one's */
    synth_set_bend(synth, &yours, SYNTH_ALL, 5 * BEND_SEMITONE);
    listen(SAMPLES_MAX / 2);
    CHECK(near(frequency(SAMPLES_MAX / 2), 440 * power_of_2(1 / 12.0), 0.0005));

    /* A fixed note. */
    i.kind = INSTRUMENT_FIXED;
    i.note = 57;
    CHECK(near(pitch_of(&i, 100, 0), 220, 0.0005));

    /* The second half, alone to be heard, and half a semitone lower. */
    i = pure();
    i.kind = INSTRUMENT_DOUBLE;
    i.half[1] = i.half[0];
    i.half[0].level[1] = 63;
    i.half[0].attack_decay[1] = 0;
    i.tune = TUNE_NONE - 32;
    CHECK(near(pitch_of(&i, 69, 0), 440 * power_of_2(-0.5 / 12), 0.0005));

    /* Over half the rate: silent. 12,544 Hz is the highest note. */
    i = pure();
    i.half[0].flags[1] = 2 | WAVE_HOLDS;
    CHECK(pitch_of(&i, 127, 0) == 0);
    CHECK(loudest(0, SAMPLES_MAX / 2) == 0);
    i.half[0].flags[1] = 1 | WAVE_HOLDS;
    pitch_of(&i, 127, 0);
    CHECK(loudest(0, SAMPLES_MAX / 2) > WAVE_LOUDEST / 2);
    i.half[0].flags[1] = WAVE_HOLDS;
    i.half[0].offset = 127;
    pitch_of(&i, 127, 0);
    CHECK(loudest(0, SAMPLES_MAX / 2) == 0);
}

/* ---- Waves ---- */

/* at: 0 to 1, in a period. */
static double wave_formula(int wave, double at)
{
    switch (wave) {
    case 0: return sine(at);
    case 1: return at < 0.5 ? sine(at) : 0;
    case 2: return at < 0.5 ? sine(at) : -sine(at);
    case 3: return at < 0.25 ? sine(at) : at >= 0.5 && at < 0.75 ? -sine(at) : 0;
    case 4: return at < 0.5 ? sine(at * 2) : 0;
    case 5: return at < 0.25 ? sine(at * 2) : at < 0.5 ? -sine(at * 2) : 0;
    case 6: return at < 0.5 ? 1 : -1;
    default: return at < 0.5 ? power_of_2(-32 * at) : -power_of_2(-32 * (1 - at));
    }
}

static void check_waves(void)
{
    Instrument i = pure();

    /* A of 27.5 Hz: 1745 samples a period, so that each of the wave's 1024 points is there. */
    for (int wave = 0; wave <= 7; wave++) {
        int wrong = 0;

        i.half[0].wave[1] = (uint8_t)wave;
        begin();
        start(&i, 21);
        listen(3500);
        for (int n = 0; n < 3500; n++) {
            double at = 27.5 * n / RATE;
            bool right = false;

            /* 1% from the formula, at this place or at most one of the wave's points away. */
            for (int away = -2; away <= 2; away++) {
                double near_it = at + away / 2048.0 + 1;
                double difference =
                    samples[n] - wave_formula(wave, near_it - (int)near_it) * WAVE_LOUDEST;
                right |= difference <= WAVE_LOUDEST / 100 && difference >= -WAVE_LOUDEST / 100;
            }
            wrong += !right;
        }
        CHECK(wrong == 0);
    }
}

static int crossings(unsigned count)
{
    int found = 0;

    for (unsigned n = 1; n < count; n++)
        found += (samples[n - 1] < 0) != (samples[n] < 0);
    return found;
}

static void check_noise(void)
{
    Instrument i = pure();

    i.half[0].wave[1] = WAVE_NOISE;
    begin();
    start(&i, 45); /* 110 Hz: 1760 values in a second */
    listen(SAMPLES_MAX);

    double sum = 0, squares = 0, highest_likeness = 0;
    for (int n = 0; n < SAMPLES_MAX; n++) {
        sum += samples[n];
        squares += (double)samples[n] * samples[n];
    }
    CHECK(sum / SAMPLES_MAX < WAVE_LOUDEST / 12 && sum / SAMPLES_MAX > -WAVE_LOUDEST / 12);
    CHECK(loudest(0, SAMPLES_MAX) > WAVE_LOUDEST * 9 / 10);
    CHECK(loudest(0, SAMPLES_MAX) <= WAVE_LOUDEST);

    /* No later part is like the beginning: it has no period, the note's (436 samples) included. */
    for (int later = 60; later < 4000; later++) {
        double likeness = 0;
        for (int n = 0; n < SAMPLES_MAX - 4000; n += 7)
            likeness += (double)samples[n] * samples[n + later];
        likeness *= 7 * (double)SAMPLES_MAX / (SAMPLES_MAX - 4000) / squares;
        if (likeness > highest_likeness)
            highest_likeness = likeness;
    }
    CHECK(highest_likeness < 0.2);

    int low = crossings(SAMPLES_MAX);
    CHECK(low > 1760 / 3 && low < 1760 * 2 / 3);
    begin();
    start(&i, 69);
    listen(SAMPLES_MAX);
    CHECK(crossings(SAMPLES_MAX) > low * 3);
}

/* ---- Two waves ---- */

static void check_two_waves(void)
{
    Instrument i = pure();
    Half *half = &i.half[0];

    /* A first wave that is as quiet as can be, 47 dB, still bends a little: no attack, no sound. */
    begin();
    start(&i, 69);
    listen(SAMPLES_MAX / 4);
    CHECK(near(amount_of(440, 12000), WAVE_LOUDEST, 0.01));
    CHECK(amount_of(880, 12000) < WAVE_LOUDEST / 200);

    /* Bent by a wave of twice its frequency: 440 + 880 and so on. */
    half->flags[0] = 2 | WAVE_HOLDS;
    half->level[0] = 24; /* 18 dB */
    half->attack_decay[0] = 0xf0;
    begin();
    start(&i, 69);
    listen(12000);
    CHECK(amount_of(1320, 12000) > WAVE_LOUDEST / 10);
    CHECK(amount_of(880, 12000) < WAVE_LOUDEST / 100);
    CHECK(loudest(0, 12000) <= WAVE_LOUDEST);

    /* The same two, added up. */
    half->feedback = WAVES_ADDED;
    half->level[0] = 8; /* 6 dB */
    begin();
    start(&i, 69);
    listen(12000);
    CHECK(near(amount_of(440, 12000), WAVE_LOUDEST, 0.01));
    CHECK(near(amount_of(880, 12000), WAVE_LOUDEST / 2, 0.01));
    CHECK(amount_of(1320, 12000) < WAVE_LOUDEST / 100);

    /* Feedback: more of it, more of the other frequencies. */
    half->level[0] = 0;
    half->level[1] = 63;
    half->attack_decay[1] = 0;
    double before = 0;
    for (int feedback = 0; feedback < 8; feedback++) {
        half->feedback = (uint8_t)(feedback << 1 | WAVES_ADDED);
        begin();
        start(&i, 69); /* the first wave is at 880 */
        listen(12000);
        CHECK(loudest(0, 12000) <= WAVE_LOUDEST);
        CHECK(loudest(0, 12000) > WAVE_LOUDEST / 2);
        /* After 3 it is the higher ones that grow. */
        double others = amount_of(1760, 12000);
        if (feedback == 0)
            CHECK(others < WAVE_LOUDEST / 200);
        else if (feedback <= 3)
            CHECK(others > before * 1.5);
        before = others;
    }
}

/* ---- Envelopes ---- */

/* Milliseconds until the loudness of the square wave that plays is over the limit, or under it. */
static double time_until(bool over, double limit)
{
    for (unsigned n = 0; n < 60 * RATE; n += 48) {
        listen(48);
        int32_t now = loudest(47, 48);
        if (over ? now >= limit : now <= limit)
            return n / 48.0 + 1;
    }
    return -1;
}

/* Key 0 has nothing added to the rates. A square shows the envelope in each sample. */
static Instrument square(int attack_decay, int sustain_release, bool holds)
{
    Instrument i = pure();

    i.half[0].wave[1] = 6;
    i.half[0].flags[1] = (uint8_t)(1 | (holds ? WAVE_HOLDS : 0));
    i.half[0].attack_decay[1] = (uint8_t)attack_decay;
    i.half[0].sustain_release[1] = (uint8_t)sustain_release;
    return i;
}

#define LOWEST_KEY 0

static void check_envelope(void)
{
    Instrument i;

    /* Attacks: rates 4, 8, 20, 40. */
    static const struct {
        int number;
        double attack_ms, fall_ms;
    } rates[] = { { 1, 2826, 39281 }, { 2, 1413, 19640 }, { 5, 176.6, 2455 }, { 10, 5.52, 76.7 } };
    for (int n = 0; n < 4; n++) {
        i = square(rates[n].number << 4, 0x00, true);
        begin();
        start(&i, LOWEST_KEY);
        /* time_until is right to 1 ms. */
        double ms = time_until(true, WAVE_LOUDEST - 1);
        CHECK(ms > rates[n].attack_ms * 0.95 - 1 && ms < rates[n].attack_ms * 1.05 + 1);

        /* 48 dB is half of the way: 16 of 4096. */
        i = square(0xf0 | rates[n].number, 0xf0, true);
        begin();
        start(&i, LOWEST_KEY);
        ms = time_until(false, WAVE_LOUDEST / 256);
        CHECK(ms > rates[n].fall_ms / 2 * 0.95 - 1 && ms < rates[n].fall_ms / 2 * 1.05 + 1);

        i = square(0xf0, rates[n].number, true);
        begin();
        start(&i, LOWEST_KEY);
        synth_let_go(synth, &mine, 0, LOWEST_KEY);
        ms = time_until(false, WAVE_LOUDEST / 256);
        CHECK(ms > rates[n].fall_ms / 2 * 0.95 - 1 && ms < rates[n].fall_ms / 2 * 1.05 + 1);
    }

    /* In between, 6/4: rate 6 is number 1 with 2 from the pitch, K = 8 (C4, C5: 10) / 4. */
    i = square(0xf1, 0xf0, true);
    begin();
    start(&i, 60);
    CHECK(near(time_until(false, WAVE_LOUDEST / 256), 39281 / 2 / 1.5, 0.05));
    /* All of it: 4 + 8 is rate 12. */
    i.half[0].flags[1] |= WAVE_FASTER_WHEN_HIGH;
    begin();
    start(&i, 60);
    CHECK(near(time_until(false, WAVE_LOUDEST / 256), 39281 / 2 / 4, 0.05));
    /* From G up one more: 13. */
    begin();
    start(&i, 67);
    CHECK(near(time_until(false, WAVE_LOUDEST / 256), 39281 / 2 / 5, 0.05));

    /* At once. */
    i = square(0xf0, 0x00, true);
    begin();
    start(&i, LOWEST_KEY);
    listen(1);
    CHECK(samples[0] == WAVE_LOUDEST);

    /* The sustain level, for as long as it is held. */
    for (int level = 0; level < 16; level++) {
        i = square(0xff, level << 4 | 15, true);
        begin();
        start(&i, LOWEST_KEY);
        skip(RATE / 2);
        listen(48);
        double expected = WAVE_LOUDEST * from_db(level == 15 ? -93 : -3.0 * level);
        CHECK(loudest(0, 48) - expected < 3 + expected / 100 &&
              expected - loudest(0, 48) < 3 + expected / 100);
        CHECK(synth_notes(synth) == 1);
        synth_let_go(synth, &mine, 0, LOWEST_KEY);
        listen(RATE / 50);
        CHECK(synth_notes(synth) == 0);
    }

    /* Without holding it goes on, and ends by itself. */
    i = square(0xff, 0x48, false);
    begin();
    start(&i, LOWEST_KEY);
    skip(RATE / 100);
    CHECK(synth_notes(synth) == 1);
    /* 84 of 96 dB at rate 32. */
    skip(RATE * 39281ull / 128 / 1000 * 80 / 96);
    CHECK(synth_notes(synth) == 1);
    skip(RATE * 39281ull / 128 / 1000 * 15 / 96);
    CHECK(synth_notes(synth) == 0);

    /* Let go in the middle of the attack: down from there. */
    i = square(0x40, 0x06, true);
    begin();
    start(&i, LOWEST_KEY);
    CHECK(time_until(true, WAVE_LOUDEST / 2) > 0);
    synth_let_go(synth, &mine, 0, LOWEST_KEY);
    int32_t before = WAVE_LOUDEST * 6 / 10;
    bool rose = false;
    for (int n = 0; n < 100; n++) {
        listen(480);
        rose |= loudest(0, 480) > before + 1; /* 1: rounded */
        before = loudest(0, 480);
    }
    CHECK(!rose);
    CHECK(before < WAVE_LOUDEST / 4);

    /* 0 never moves: an attack that never comes, a decay and a release that never end. */
    i = square(0x00, 0x0f, true);
    begin();
    start(&i, LOWEST_KEY);
    listen(RATE / 2);
    CHECK(loudest(0, RATE / 2) == 0);
    CHECK(synth_notes(synth) == 1);
    synth_let_go(synth, &mine, 0, LOWEST_KEY);
    listen(8);
    CHECK(synth_notes(synth) == 0);
    i = square(0xf0, 0xf0, true);
    begin();
    start(&i, LOWEST_KEY);
    synth_let_go(synth, &mine, 0, LOWEST_KEY);
    listen(RATE / 2);
    CHECK(loudest(RATE / 2 - 1, RATE / 2) == WAVE_LOUDEST);
    CHECK(synth_notes(synth) == 1);
}

/* ---- Loudness ---- */

static double loudness_of(const Instrument *instrument, int key, unsigned quietness)
{
    const Note note = { .owner = &mine, .key = (uint8_t)key, .instrument = instrument,
                        .quietness = quietness };

    begin();
    synth_start(synth, &note);
    listen(4800);
    return loudest(0, 4800);
}

static void check_loudness(void)
{
    static const double for_octave[4] = { 0, 3, 1.5, 6 };
    Instrument i = pure();
    Half *half = &i.half[0];

    for (int level = 0; level < 32; level += 5) {
        half->level[1] = (uint8_t)level;
        CHECK(near(loudness_of(&i, 69, 0), WAVE_LOUDEST * from_db(-0.75 * level), 0.02));
    }
    for (int bits = 0; bits < 4; bits++) {
        half->level[1] = (uint8_t)(bits << 6);
        /* 440 Hz is 3.178 octaves over 48.6. */
        CHECK(near(loudness_of(&i, 69, 0), WAVE_LOUDEST * from_db(-for_octave[bits] * 3.178), 0.02));
        CHECK(near(loudness_of(&i, 24, 0), WAVE_LOUDEST, 0.01)); /* 32.7 Hz */
    }

    half->level[1] = 0;
    CHECK(near(loudness_of(&i, 69, QUIETNESS_HALF), WAVE_LOUDEST / 2, 0.01));
    CHECK(loudness_of(&i, 69, QUIETNESS_SILENT) == 0);

    /* The channel's, on top. It doesn't change how much a wave bends the other. */
    loudness_of(&i, 69, QUIETNESS_HALF);
    synth_set_quietness(synth, &mine, 0, QUIETNESS_HALF);
    synth_set_quietness(synth, &mine, 1, QUIETNESS_SILENT);
    synth_set_quietness(synth, &yours, 0, QUIETNESS_SILENT);
    listen(4800);
    CHECK(near(loudest(0, 4800), WAVE_LOUDEST / 4, 0.01));
    half->attack_decay[0] = 0xf0;
    half->level[0] = 24;
    loudness_of(&i, 69, 0);
    double bent = amount_of(880, 4800);
    loudness_of(&i, 69, QUIETNESS_HALF);
    CHECK(near(amount_of(880, 4800), bent / 2, 0.02));

    /* Tremolo: 1 dB, 3.7 times in a second. */
    i = square(0xf0, 0x00, true);
    i.half[0].flags[1] |= WAVE_TREMOLO;
    begin();
    start(&i, 69);
    listen(SAMPLES_MAX);
    int32_t lowest = INT32_MAX;
    int turns = 0;
    for (int n = 0; n < SAMPLES_MAX; n++) {
        lowest = abs(samples[n]) < lowest ? abs(samples[n]) : lowest;
        turns += n > 0 && abs(samples[n - 1]) >= WAVE_LOUDEST * 0.944 &&
                 abs(samples[n]) < WAVE_LOUDEST * 0.944; /* half of it */
    }
    CHECK(loudest(0, SAMPLES_MAX) == WAVE_LOUDEST);
    CHECK(near(lowest, WAVE_LOUDEST * from_db(-1), 0.005));
    CHECK(turns == 4); /* 3.7, and it begins at the loudest */

    /* Vibrato: 7 cents, 6.1 times in a second. By the frequency of each 10 periods. */
    i = pure();
    i.half[0].flags[1] |= WAVE_VIBRATO;
    begin();
    start(&i, 93); /* 1760 Hz */
    listen(SAMPLES_MAX);
    double highest = 0, deepest = 1e9, before = 0, last = -1;
    int count = 0;
    turns = 0;
    for (int n = 1; n < SAMPLES_MAX; n++) {
        int32_t a = samples[n - 1], b = samples[n];
        if (a >= 0 || b < 0 || ++count % 10 != 0)
            continue;
        double at = n - 1 + (double)-a / (b - a);
        if (last >= 0) {
            double hz = 10 * (double)RATE / (at - last);
            highest = hz > highest ? hz : highest;
            deepest = hz < deepest ? hz : deepest;
            turns += before > 0 && before < 1760 && hz >= 1760;
            before = hz;
        }
        last = at;
    }
    CHECK(near(highest / 1760, power_of_2(7 / 1200.0), 0.0005));
    CHECK(near(deepest / 1760, power_of_2(-7 / 1200.0), 0.0005));
    CHECK(turns == 6);
}

/* ---- Voices ---- */

/* Is a note with this key there? Letting it go, with a fast release, changes how many sound. */
static bool sounds(const void *owner, int channel, int key)
{
    unsigned before = synth_notes(synth);

    synth_let_go(synth, owner, channel, key);
    skip(RATE / 10);
    return synth_notes(synth) < before;
}

static void check_voices(void)
{
    Instrument one = pure(), two = pure(), slow = pure();

    two.kind = INSTRUMENT_DOUBLE;
    two.half[1] = two.half[0];
    slow.half[0].sustain_release[1] = 0x03;

    /* 16 double notes fit, and the 17th takes only second halves: of 0 and 1. */
    begin();
    for (int key = 0; key < 16; key++)
        start(&two, 40 + key);
    CHECK(synth_notes(synth) == 16);
    start(&two, 40 + 16);
    CHECK(synth_notes(synth) == 17);
    for (int n = 0; n < 7; n++) /* two each: all the halves of the first 16 */
        start(&two, 57 + n);
    CHECK(synth_notes(synth) == 24);
    for (int key = 40; key < 64; key++)
        CHECK(sounds(&mine, 0, key));
    CHECK(synth_notes(synth) == 0);

    /* Then the oldest that was let go, then the oldest. */
    begin();
    for (int key = 0; key < VOICES; key++)
        start(&slow, 40 + key);
    synth_let_go(synth, &mine, 0, 45);
    synth_let_go(synth, &mine, 0, 43);
    skip(480);
    CHECK(synth_notes(synth) == VOICES);
    start_on(&yours, 0, &one, 100); /* takes 43 */
    start_on(&yours, 0, &one, 101); /* takes 45 */
    start_on(&yours, 0, &one, 102); /* takes 40 */
    CHECK(synth_notes(synth) == VOICES);
    for (int key = 100; key < 103; key++)
        CHECK(sounds(&yours, 0, key));
    synth_let_go(synth, &mine, 0, 43);
    synth_let_go(synth, &mine, 0, 45);
    synth_let_go(synth, &mine, 0, 40);
    skip(15 * RATE);
    CHECK(synth_notes(synth) == VOICES - 3); /* none of the others was let go */

    /* A double note never takes its own half. */
    synth_init(synth, 2, RATE);
    start(&one, 40);
    start(&one, 41);
    start(&two, 42);
    CHECK(synth_notes(synth) == 1);
    start(&two, 43);
    CHECK(synth_notes(synth) == 1);
    synth_let_go(synth, &mine, 0, 43);
    skip(RATE / 10);
    CHECK(synth_notes(synth) == 0);

    /* Neither a taken voice nor a stopped one jumps: a sine of 27.5 Hz moves 15 in a sample, and
     * the way to 0 is WAVE_LOUDEST / 48. */
    synth_init(synth, 2, RATE);
    start(&one, 21);
    start(&one, 21);
    skip(RATE * 10 / 275 / 4); /* at the top */
    int32_t before = 2 * WAVE_LOUDEST;
    for (int n = 0; n < 4; n++) {
        if (n < 2)
            start(&one, 21);
        else if (n == 2)
            synth_stop(synth, &mine, SYNTH_ALL);
        listen(400);
        if (n == 0)
            before = samples[0];
        for (int at = 0; at < 400; at++) {
            CHECK(abs(samples[at] - before) < 2 * WAVE_LOUDEST / 48 + 50);
            before = samples[at];
        }
    }
    CHECK(before == 0);
    CHECK(synth_notes(synth) == 0);

    /* Only the owner's and the channel's. */
    begin();
    start_on(&mine, 0, &one, 60);
    start_on(&mine, 0, &one, 64);
    start_on(&mine, 1, &one, 60);
    start_on(&yours, 0, &one, 60);
    synth_let_go(synth, &mine, 0, 60);
    skip(RATE / 10);
    CHECK(synth_notes(synth) == 3);
    synth_let_go(synth, &mine, 0, SYNTH_ALL);
    skip(RATE / 10);
    CHECK(synth_notes(synth) == 2);
    synth_stop(synth, &mine, 0);
    CHECK(synth_notes(synth) == 2);
    synth_let_go(synth, &mine, SYNTH_ALL, SYNTH_ALL);
    skip(RATE / 10);
    CHECK(synth_notes(synth) == 1);
    synth_stop(synth, &yours, SYNTH_ALL);
    CHECK(synth_notes(synth) == 0);
}

/* The same samples in any pieces, and added to what is there. */
static void check_pieces(void)
{
    Instrument i = pure();
    int32_t *whole = mem_alloc(1000 * sizeof *whole);

    CHECK(whole);
    if (!whole)
        return;
    begin();
    start(&i, 69);
    memset(whole, 0, 1000 * sizeof *whole);
    synth_add(synth, whole, 1000);
    begin();
    start(&i, 69);
    for (int n = 0; n < 1000; n++)
        samples[n] = 5;
    for (unsigned at = 0, size = 0; at < 1000; at += size) {
        size = at % 13 + 1 < 1000 - at ? at % 13 + 1 : 1000 - at;
        synth_add(synth, samples + at, size);
    }
    bool same = true;
    for (int n = 0; n < 1000; n++)
        same &= samples[n] == whole[n] + 5;
    CHECK(same);
    mem_free(whole);
}

/* Any bytes are an instrument. */
static void check_random(void)
{
    uint8_t *bytes = mem_alloc(sizeof(Instrument)); /* on its own, for make test-memory */
    int wrong = 0;

    CHECK(bytes);
    if (!bytes)
        return;
    synth_init(synth, AUDIO_VOICES, RATE);
    for (int n = 0; n < 10000; n++) {
        uint8_t about[8];

        random_bytes(bytes, sizeof(Instrument));
        random_bytes(about, sizeof about);
        const Note note = { .owner = about[0] & 1 ? &mine : &yours, .channel = about[1] & 15,
                            .key = about[2] & 127, .instrument = (const Instrument *)bytes,
                            .quietness = about[3], .channel_quietness = about[4],
                            .bend = (about[5] - 128) * 48 };
        synth_start(synth, &note);
        if (about[6] < 64)
            synth_let_go(synth, note.owner, note.channel, SYNTH_ALL);
        else if (about[6] < 80)
            synth_stop(synth, note.owner, SYNTH_ALL);
        listen(about[7] % 64);
        /* The voices, and those that fade: each has at most two waves. */
        if (loudest(0, about[7] % 64) > 2 * AUDIO_VOICES * 2 * WAVE_LOUDEST ||
            synth_notes(synth) > AUDIO_VOICES)
            wrong++;
    }
    CHECK(wrong == 0);
    synth_stop(synth, &mine, SYNTH_ALL);
    synth_stop(synth, &yours, SYNTH_ALL);
    listen(100);
    listen(100);
    CHECK(loudest(0, 100) == 0);

    /* One at a time: never louder than two waves. */
    for (int n = 0; n < 1000; n++) {
        random_bytes(bytes, sizeof(Instrument));
        bytes[0] &= (uint8_t)~INSTRUMENT_DOUBLE;
        begin();
        start((const Instrument *)bytes, n % 128);
        listen(200);
        if (loudest(0, 200) > 2 * WAVE_LOUDEST)
            wrong++;
    }
    CHECK(wrong == 0);
    mem_free(bytes);
}

void kernel_main(void)
{
    synth = mem_alloc(synth_size(VOICES));
    samples = mem_alloc(SAMPLES_MAX * sizeof *samples);
    CHECK(synth && samples);
    if (!synth || !samples)
        test_end();
    check_pitch();
    check_waves();
    check_noise();
    check_two_waves();
    check_envelope();
    check_loudness();
    check_voices();
    check_pieces();
    check_random();
    mem_free(synth);
    mem_free(samples);
    test_end();
}

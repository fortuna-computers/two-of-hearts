/* What a test hears of a synthesizer: its samples, measured. The test makes both. */
#ifndef AUDIO_SOUND_H
#define AUDIO_SOUND_H

#include <stdlib.h>

#include "audio/synth.h"
#include "test.h"

#define RATE 48000
#ifndef SAMPLES_MAX
#define SAMPLES_MAX 48000
#endif
#define PI 3.14159265358979

static Synth *synth;
static int32_t *samples; /* SAMPLES_MAX */

/* ---- Mathematics: the kernel has no libm ---- */

static inline double sine(double periods)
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

static inline double power_of_2(double x)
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
static inline double from_db(double db)
{
    return power_of_2(db / 6.0205999);
}

static inline double root(double x)
{
    double guess = x > 1 ? x : 1;

    for (int i = 0; i < 60; i++)
        guess = (guess + x / guess) / 2;
    return guess;
}

static inline bool near(double value, double expected, double part)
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

/* ---- Instruments that are easy to measure ---- */

/* A pure sine at the loudest, from the first sample until it is let go, and then gone at once. */
static inline Instrument pure(void)
{
    return (Instrument){ .tune = TUNE_NONE,
                         .half[0] = { .flags = { 1 | WAVE_HOLDS, 1 | WAVE_HOLDS },
                                      .level = { 63, 0 },
                                      .attack_decay = { 0x00, 0xf0 },
                                      .sustain_release = { 0x0f, 0x0f } } };
}

/* The same, always with this key: tells which instrument plays. */
static inline Instrument pure_at(int key)
{
    Instrument i = pure();

    i.kind = INSTRUMENT_FIXED;
    i.note = (uint8_t)key;
    return i;
}

/* ---- Listening ---- */

static inline void listen(unsigned count)
{
    memset(samples, 0, count * sizeof *samples);
    synth_add(synth, samples, count);
}

static inline void skip(unsigned count)
{
    while (count > 0) {
        unsigned now = count < SAMPLES_MAX ? count : SAMPLES_MAX;
        listen(now);
        count -= now;
    }
}

/* The frequency, by where the first and last crossings upwards are. */
static inline double frequency(unsigned count)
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

static inline int32_t loudest(unsigned from, unsigned to)
{
    int32_t found = 0;

    for (unsigned i = from; i < to; i++)
        if (abs(samples[i]) > found)
            found = abs(samples[i]);
    return found;
}

/* The amplitude of one frequency in the samples: a sine at WAVE_LOUDEST gives that. */
static inline double amount_of(double hz, unsigned count)
{
    double a = 0, b = 0;

    for (unsigned i = 0; i < count; i++) {
        double at = hz * i / RATE;
        a += samples[i] * sine(at);
        b += samples[i] * sine(at + 0.25);
    }
    return root(a * a + b * b) * 2 / count;
}

#endif

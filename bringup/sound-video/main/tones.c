#include "tones.h"

#include <math.h>

#define TABLE_BITS 10
#define TABLE_SIZE (1 << TABLE_BITS)
#define REST_BITS (32 - TABLE_BITS)
#define TURN 4294967296.0
#define PEAK 32767

#define FADE_SECONDS 0.005
#define NOTE_FADE_SECONDS 0.03

static float table[TABLE_SIZE + 1];

// The start of Beethoven's "Ode to Joy".
const note_t tune[] = {
    {659.26, 0.3}, {659.26, 0.3}, {698.46, 0.3}, {783.99, 0.3}, {783.99, 0.3},
    {698.46, 0.3}, {659.26, 0.3}, {587.33, 0.3}, {523.25, 0.3}, {523.25, 0.3},
    {587.33, 0.3}, {659.26, 0.3}, {659.26, 0.45}, {587.33, 0.15}, {587.33, 0.6},
};
const int tune_notes = sizeof(tune) / sizeof(tune[0]);

void tones_init(void)
{
    for (int i = 0; i <= TABLE_SIZE; i++)
        table[i] = sin(2 * M_PI * i / TABLE_SIZE);
}

wave_t wave_sweep(double rate, double from_hz, double to_hz, double seconds)
{
    const int frames = lround(seconds * rate);
    return (wave_t){.step = from_hz / rate * TURN,
                    .growth = pow(to_hz / from_hz, 1.0 / frames),
                    .frames = frames,
                    .fade = lround(FADE_SECONDS * rate)};
}

wave_t wave_tone(double rate, double hz, double seconds)
{
    return wave_sweep(rate, hz, hz, seconds);
}

wave_t wave_silence(double rate, double seconds)
{
    wave_t wave = wave_tone(rate, 1, seconds);
    wave.step = 0;
    return wave;
}

wave_t wave_note(double rate, const note_t *note)
{
    wave_t wave = wave_tone(rate, note->hz, note->seconds);
    wave.fade = lround(NOTE_FADE_SECONDS * rate);
    return wave;
}

bool wave_ended(const wave_t *wave)
{
    return wave->frame >= wave->frames;
}

static float sine(uint32_t phase)
{
    const uint32_t i = phase >> REST_BITS;
    const float rest = (phase & ((1u << REST_BITS) - 1)) / (float)(1u << REST_BITS);
    return table[i] + (table[i + 1] - table[i]) * rest;
}

static float gain(const wave_t *wave)
{
    const int left = wave->frames - 1 - wave->frame;
    const int edge = wave->frame < left ? wave->frame : left;
    return edge < wave->fade ? (float)edge / wave->fade : 1;
}

void wave_fill(wave_t *wave, frame_t *block)
{
    for (int i = 0; i < SOUND_BLOCK_FRAMES; i++) {
        int16_t sample = 0;
        if (!wave_ended(wave)) {
            sample = lroundf(PEAK * gain(wave) * sine(wave->phase));
            wave->phase += (uint32_t)wave->step;
            wave->step *= wave->growth;
            wave->frame++;
        }
        block[i] = (frame_t){sample, sample};
    }
}

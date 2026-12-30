/* Makes a piece for the speaker of the sum of all that plays. What is too loud is turned down for a
 * moment, not cut. It has no lock: one thread uses all of it.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_MIXER_H
#define AUDIO_MIXER_H

#include <stdbool.h>
#include <stdint.h>

#define SAMPLE_MAX 32767
#define MIXER_FULL 65536 /* the gain when nothing is turned down */

typedef struct {
    uint32_t gain; /* at the end of the last piece */
    unsigned rate;
} Mixer;

/* rate: samples in a second. */
void mixer_init(Mixer *mixer, unsigned rate);

/* sum: count samples. piece gets each of them `channels` times. True: they were turned down. */
bool mixer_make(Mixer *mixer, const int32_t *sum, unsigned count, unsigned channels, int16_t *piece);

#endif

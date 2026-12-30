#include "audio/mixer.h"

#define RISE_MS 200 /* from silence to MIXER_FULL */

void mixer_init(Mixer *mixer, unsigned rate)
{
    *mixer = (Mixer){ .gain = MIXER_FULL, .rate = rate };
}

static uint32_t loudness(int32_t sample)
{
    return sample < 0 ? -(uint32_t)sample : (uint32_t)sample;
}

/* The highest gain with which the loudest sample fits. */
static uint32_t highest_gain(const int32_t *sum, unsigned count)
{
    uint32_t loudest = SAMPLE_MAX;

    for (unsigned i = 0; i < count; i++)
        if (loudness(sum[i]) > loudest)
            loudest = loudness(sum[i]);
    return (uint32_t)((uint64_t)SAMPLE_MAX * MIXER_FULL / loudest);
}

/* The first sample that is too loud with this gain. There is one. */
static unsigned first_too_loud(const int32_t *sum, uint32_t gain)
{
    unsigned i = 0;

    while ((uint64_t)loudness(sum[i]) * gain <= (uint64_t)SAMPLE_MAX * MIXER_FULL)
        i++;
    return i;
}

static void put(int16_t **piece, unsigned channels, int32_t sample)
{
    for (unsigned c = 0; c < channels; c++)
        *(*piece)++ = (int16_t)sample;
}

bool mixer_make(Mixer *mixer, const int32_t *sum, unsigned count, unsigned channels, int16_t *piece)
{
    uint32_t from = mixer->gain, to = highest_gain(sum, count);
    unsigned way = count; /* samples in which the gain gets there, in a line */

    if (from == MIXER_FULL && to == MIXER_FULL) {
        for (unsigned i = 0; i < count; i++)
            put(&piece, channels, sum[i]);
        return false;
    }
    if (to < from) {
        /* There before the first that is too loud, so that nothing is ever cut. */
        way = first_too_loud(sum, from);
    } else {
        uint32_t rise = (uint32_t)((uint64_t)MIXER_FULL * count * 1000 / (mixer->rate * RISE_MS));

        if (to - from > rise)
            to = from + rise;
    }
    for (unsigned i = 0; i < count; i++) {
        int64_t gain = i < way ? from + ((int64_t)to - from) * i / way : to;

        put(&piece, channels, (int32_t)(sum[i] * gain / MIXER_FULL));
    }
    mixer->gain = to;
    return true;
}

/* How long the synthesizer takes for a piece of 5 ms with all its voices, while the drivers run. */
#include <inttypes.h>

#include "audio/synth.h"
#include "driver.h"
#include "log.h"
#include "platform_limits.h"
#include "test.h"

#define RATE 48000
#define SAMPLES 240 /* a piece */
#define PIECES 400

/* A quarter of a core is 1,250 us of each 5 ms, and the mixer needs up to about 250. */
#define AVERAGE_US 1000
#define NOISE_US 1250 /* only noise, which no music has */

static int32_t samples[SAMPLES];

/* All on: both waves have tremolo and vibrato, and the first bends itself and the second. */
static Instrument busy(int wave)
{
    Half half = { .flags = { 0xe2, 0xe1 }, .level = { 16, 0 }, .attack_decay = { 0xf1, 0xf1 },
                  .sustain_release = { 0xf1, 0xf1 }, .wave = { (uint8_t)wave, (uint8_t)wave },
                  .feedback = 5 << 1 };

    return (Instrument){ .kind = INSTRUMENT_DOUBLE, .tune = TUNE_NONE + 4, .half = { half, half } };
}

static uint32_t measure(Synth *synth, const char *what, int first_wave, int last_wave)
{
    uint64_t sum_us = 0;
    uint32_t slowest_us = 0;
    int wave = first_wave;

    synth_init(synth, AUDIO_VOICES, RATE);
    for (int i = 0; i < AUDIO_VOICES / 2; i++) {
        const Instrument instrument = busy(wave);
        const Note note = { .key = (uint8_t)(40 + i), .instrument = &instrument };

        synth_start(synth, &note);
        wave = wave == last_wave ? first_wave : wave + 1;
    }
    for (int i = 0; i < PIECES; i++) {
        memset(samples, 0, sizeof samples);
        uint64_t start_us = time_now_us();
        synth_add(synth, samples, SAMPLES);
        uint32_t us = (uint32_t)(time_now_us() - start_us);

        sum_us += us;
        slowest_us = us > slowest_us ? us : slowest_us;
        if (i % 20 == 0)
            thread_sleep(1);
    }
    CHECK(synth_notes(synth) == AUDIO_VOICES / 2);
    log_info("test", "%d voices, %s: %" PRIu32 " us on average, %" PRIu32 " us the slowest",
             AUDIO_VOICES, what, (uint32_t)(sum_us / PIECES), slowest_us);
    return (uint32_t)(sum_us / PIECES);
}

void kernel_main(void)
{
    Synth *synth = mem_alloc(synth_size(AUDIO_VOICES));

    CHECK(synth);
    if (!synth)
        test_end();
    drivers_start(platform_drivers);
    thread_sleep(3000);
    CHECK(measure(synth, "all the waves", 0, WAVE_NOISE) < AVERAGE_US);
    CHECK(measure(synth, "AdLib's waves", 0, 7) < AVERAGE_US);
    CHECK(measure(synth, "only noise", WAVE_NOISE, WAVE_NOISE) < NOISE_US);
    test_end();
}

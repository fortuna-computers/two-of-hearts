/* The synthesizer gives the same samples on every platform as on the PC, where audio-synth.c, too
 * large for the board, measures the sound. After a change of the sound, the test prints the new
 * checksum. */
#include "audio/synth.h"
#include "crc32.h"
#include "kernel.h"
#include "test.h"

#define VOICES 16
#define NOTES 500
#define SAMPLES 240
#define EXPECTED 0xf213a96au

static uint32_t state = 1;

static uint8_t next_byte(void)
{
    state = state * 1103515245 + 12345;
    return (uint8_t)(state >> 16);
}

void kernel_main(void)
{
    static int32_t samples[SAMPLES];
    Synth *synth = mem_alloc(synth_size(VOICES));
    uint32_t checksum = 0;
    int silent = 0;

    CHECK(synth);
    if (!synth)
        test_end();
    synth_init(synth, VOICES, 48000);
    for (int n = 0; n < NOTES; n++) {
        Instrument instrument;

        for (size_t i = 0; i < sizeof instrument; i++)
            ((uint8_t *)&instrument)[i] = next_byte();
        for (int i = 0; i < 2; i++) {
            Half *half = &instrument.half[i];
            half->wave[0] %= WAVE_NOISE + 1;
            half->wave[1] %= WAVE_NOISE + 1;
            half->attack_decay[1] |= 0x80; /* these three: or many would hardly be heard */
            half->level[1] &= 0xcf;
            half->offset /= 8;
        }
        const Note note = { .channel = next_byte() % 4, .key = next_byte() % 128,
                            .instrument = &instrument, .quietness = next_byte(),
                            .bend = next_byte() - 128 };
        synth_start(synth, &note);
        if (n % 3 == 0)
            synth_let_go(synth, NULL, next_byte() % 4, SYNTH_ALL);
        if (n % 5 == 0)
            synth_set_bend(synth, NULL, note.channel, next_byte() * 4);
        if (n % 7 == 0)
            synth_set_quietness(synth, NULL, note.channel, next_byte() * 2u);
        if (n % 50 == 0)
            synth_stop(synth, NULL, SYNTH_ALL);

        memset(samples, 0, sizeof samples);
        synth_add(synth, samples, SAMPLES);
        silent += samples[SAMPLES - 1] == 0;
        checksum = crc32(checksum, samples, sizeof samples);
    }
    CHECK(silent < NOTES / 10);
    if (checksum != EXPECTED) {
        char text[40];
        snprintf(text, sizeof text, "the checksum is 0x%08x\n", (unsigned)checksum);
        test_print(text);
    }
    CHECK(checksum == EXPECTED);
    mem_free(synth);
    test_end();
}

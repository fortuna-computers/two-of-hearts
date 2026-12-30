/* The mixer: what fits stays as it is, and what is too loud is turned down, without a jump. */
#include <stdlib.h>

#include "audio/mixer.h"
#include "test.h"

#define COUNT 240
#define RATE 48000
#define PERIOD 480 /* 100 Hz, a slow wave: its neighbors are close */

static int32_t sum[COUNT];
static int16_t piece[2 * COUNT];

/* A triangle, which begins at 0 and has whole turns in 2 pieces. */
static int32_t wave(unsigned at, int32_t loudest)
{
    int32_t place = (int32_t)(at % PERIOD), quarter = PERIOD / 4;
    int32_t height = place < quarter ? place : place < 3 * quarter ? 2 * quarter - place
                                                                   : place - 4 * quarter;

    return loudest / quarter * height;
}

static void test_fits(void)
{
    Mixer mixer;

    mixer_init(&mixer, RATE);
    for (int i = 0; i < COUNT; i++)
        sum[i] = i % 2 ? SAMPLE_MAX - i : i - SAMPLE_MAX;
    CHECK(!mixer_make(&mixer, sum, COUNT, 1, piece));
    for (int i = 0; i < COUNT; i++)
        CHECK(piece[i] == sum[i]);
    CHECK(!mixer_make(&mixer, sum, COUNT, 2, piece));
    for (int i = 0; i < COUNT; i++)
        CHECK(piece[2 * i] == sum[i] && piece[2 * i + 1] == sum[i]);
}

/* 4 streams as loud as can be, and then one alone. */
static void test_too_loud(void)
{
    const int32_t most = 4 * SAMPLE_MAX;
    Mixer mixer;
    int last = 0, loudest = 0, pieces = 0;
    unsigned at = 0;

    mixer_init(&mixer, RATE);
    for (int n = 0; n < 40; n++) {
        for (int i = 0; i < COUNT; i++)
            sum[i] = wave(at++, most);
        CHECK(mixer_make(&mixer, sum, COUNT, 1, piece));
        loudest = 0;
        for (int i = 0; i < COUNT; i++) {
            /* The wave itself moves by 1092, and falling from 1 to 1/4 can't take away more. */
            CHECK(abs(piece[i] - last) <= 1100 && abs(piece[i]) <= SAMPLE_MAX);
            CHECK((piece[i] >= 0) == (sum[i] >= 0) || piece[i] == 0);
            last = piece[i];
            loudest = abs(last) > loudest ? abs(last) : loudest;
        }
        CHECK(loudest > SAMPLE_MAX * 95 / 100);
    }
    CHECK(mixer.gain > MIXER_FULL / 4 - 200 && mixer.gain < MIXER_FULL / 4 + 200);

    last = 0; /* the loud wave stopped, which is a jump of its own */
    for (int before = 0;; before = loudest) {
        for (int i = 0; i < COUNT; i++)
            sum[i] = wave(at++, 12000);
        if (!mixer_make(&mixer, sum, COUNT, 1, piece))
            break;
        loudest = 0;
        for (int i = 0; i < COUNT; i++) {
            CHECK(abs(piece[i] - last) <= 104);
            last = piece[i];
            loudest = abs(last) > loudest ? abs(last) : loudest;
        }
        CHECK(loudest >= before);
        pieces++;
    }
    CHECK(pieces >= 30 && pieces <= 31); /* three quarters of 200 ms */
    CHECK(loudest > 11900);
}

/* A jump in the sum itself, also at the first sample: turned down at once, never cut. */
static void test_sudden(void)
{
    static const int32_t loud[] = { 32768, 40000, 1000000, 8 * SAMPLE_MAX };

    for (unsigned n = 0; n < sizeof loud / sizeof loud[0]; n++)
        for (int where = 0; where < COUNT; where += 79) {
            Mixer mixer;

            mixer_init(&mixer, RATE);
            for (int i = 0; i < COUNT; i++)
                sum[i] = i < where ? 30000 : i % 2 ? loud[n] : -loud[n];
            CHECK(mixer_make(&mixer, sum, COUNT, 1, piece));
            for (int i = 0; i < COUNT; i++)
                CHECK(abs(piece[i]) <= SAMPLE_MAX &&
                      (i < where || abs(piece[i]) >= SAMPLE_MAX - 20) &&
                      (piece[i] > 0) == (sum[i] > 0));
            CHECK(where == 0 || piece[0] == 30000);
        }
}

void kernel_main(void)
{
    test_fits();
    test_too_loud();
    test_sudden();
    test_end();
}

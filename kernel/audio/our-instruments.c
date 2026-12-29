#include "instruments.h"

const Instrument our_instruments[OUR_INSTRUMENTS] = {
    { /* The beep: at once, and falls by 60 dB in about 130 ms. The first wave, very quiet, takes
       * away a little of the dullness of a sine. */
      .tune = TUNE_NONE,
      .half[0] = { .flags = { 2, 1 },
                   .level = { 48, 0 },
                   .attack_decay = { 0xf8, 0xf8 },
                   .sustain_release = { 0xf8, 0xf8 } } },
};

/* A short hiss, high enough to have all the frequencies. */
const Instrument our_cabasa = {
    .kind = INSTRUMENT_FIXED,
    .note = 96,
    .tune = TUNE_NONE,
    .half[0] = { .flags = { 1, 1 },
                 .level = { 63, 4 },
                 .attack_decay = { 0x00, 0xf8 },
                 .sustain_release = { 0x00, 0xf8 },
                 .wave = { 0, WAVE_NOISE } },
};

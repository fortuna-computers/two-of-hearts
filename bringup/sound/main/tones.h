// Makes the test sounds, a block at a time. Frequencies are right at any sample rate.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sound.h"

typedef struct {
    uint32_t phase;       // of a turn: 2^32 is a whole one
    double step, growth;  // phase per frame, and its factor per frame (1 for a steady tone)
    int frame, frames, fade;
} wave_t;

typedef struct {
    float hz;
    float seconds;
} note_t;

extern const note_t tune[];
extern const int tune_notes;

void tones_init(void);
wave_t wave_tone(double rate, double hz, double seconds); // 5 ms of fade at each end
wave_t wave_silence(double rate, double seconds);
wave_t wave_sweep(double rate, double from_hz, double to_hz, double seconds);
wave_t wave_note(double rate, const note_t *note); // softer edges
bool wave_ended(const wave_t *wave);
void wave_fill(wave_t *wave, frame_t *block); // silence after the end

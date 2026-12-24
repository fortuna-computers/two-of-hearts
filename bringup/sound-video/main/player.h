// Plays sound from its own task on core 0, above the main task, and times it.
// sound_start() and tones_init() must come before.
#pragma once

#include <stdbool.h>

typedef enum {
    PLAY_TUNE,    // in a loop
    PLAY_SILENCE, // and record the microphone
} program_t;

typedef struct {
    bool ok; // false if a write or read failed, already printed
    int gaps;
    double rate;       // measured, in samples/s
    double longest_ms; // between the ends of two writes; 5 is the normal time
    double noise_db;   // PLAY_SILENCE only: the microphone's RMS, 0 being a full-scale constant
} player_stats_t;

bool player_start(program_t program); // with the amplifier on

// Amplifier off, then the sound. The figures are of the whole time since the start.
player_stats_t player_stop(void);

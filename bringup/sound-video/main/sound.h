// The board's sound: ES8311 codec, speaker amplifier and the I2S link to both.
// 16 bits, two channels. What the codec returns: left is the microphone, right is what its DAC
// was given.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SOUND_BLOCK_FRAMES 240 // one DMA buffer, 5 ms

typedef struct {
    int16_t left, right;
} frame_t;

typedef enum {
    CLOCK_APLL,        // 48,000 samples/s
    CLOCK_160M_UNEVEN, // 48,000 on average, with a fractional divider
    CLOCK_160M_EVEN,   // 160 MHz divided by exactly 13: 48,076.9
    CLOCK_COUNT
} sound_clock_t;

typedef struct {
    int64_t frames;  // sent since the start, sound or automatic silence
    int64_t time_us; // when the last of them was sent
    int gaps;        // buffers not refilled in time, since the last call
    int lost;        // recorded buffers not read in time, since the last call
} sound_stats_t;

// All print what failed and return false.
bool sound_start(void); // amplifier off, volume 0
bool sound_check_chip(void);
bool sound_set_clock(sound_clock_t clock);
bool sound_set_volume(int volume); // 0 to 100; 100 is 0 dB
bool sound_write(const frame_t *block);
bool sound_read(frame_t *block);
// After a pause in the writing: fills the output with silence, drops old recording and clears the
// counters, so that a new measurement starts clean.
bool sound_resume(void);

double sound_rate(sound_clock_t clock); // samples per second, by the arithmetic of the dividers
void sound_amplifier(bool on);
sound_stats_t sound_stats(void);

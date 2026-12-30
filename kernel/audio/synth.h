/* The synthesizer: turns instruments and notes into samples. An instrument has the numbers of an
 * AdLib one, and noise. It has no lock: one thread uses all of it, the one of the module `audio`.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_SYNTH_H
#define AUDIO_SYNTH_H

#include <stddef.h>
#include <stdint.h>

#include "instrument.h"

typedef struct Synth Synth;

/* Quietness: each 256 halve the sound (6 dB); from 4096 on it is silent. */
#define QUIETNESS_HALF 256
#define QUIETNESS_SILENT 4096

#define BEND_SEMITONE 256

/* A wave at its loudest, where 32768 is the loudest that the speaker plays. */
#define WAVE_LOUDEST 4096

typedef struct {
    const void *owner; /* only compared: who may change or let go of the note, with the channel */
    uint8_t channel, key;
    const Instrument *instrument; /* copied */
    unsigned quietness;           /* of this note */
    unsigned channel_quietness;   /* added to it; synth_set_quietness changes it */
    int bend;                     /* in 1/BEND_SEMITONE */
} Note;

/* For channel and key: all of them. */
#define SYNTH_ALL (-1)

/* The memory that synth_init needs. At least 2 voices: a double note takes 2, any other 1. */
size_t synth_size(unsigned voices);

/* The memory stays in use, and is the synthesizer. rate: samples in a second, 8000 to 48000. */
Synth *synth_init(void *memory, unsigned voices, unsigned rate);

/* Without a free voice, takes one of an older note. */
void synth_start(Synth *synth, const Note *note);

/* The notes with this key end as their instrument says. */
void synth_let_go(Synth *synth, const void *owner, int channel, int key);

/* The owner is gone: lets all its notes go, and no owner reaches them any more, also not a new one at the
 * same address. Those that would sound forever are stopped. */
void synth_leave(Synth *synth, const void *owner);

/* Silence at once, but without a click. */
void synth_stop(Synth *synth, const void *owner, int channel);

/* Also for the notes that already sound. */
void synth_set_quietness(Synth *synth, const void *owner, int channel, unsigned channel_quietness);
void synth_set_bend(Synth *synth, const void *owner, int channel, int bend);

/* How many notes sound, those that were let go included. */
unsigned synth_notes(const Synth *synth);

/* Adds the next samples to those that are there. */
void synth_add(Synth *synth, int32_t *samples, unsigned count);

#endif

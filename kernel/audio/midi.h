/* A stream of MIDI messages, which plays on the synthesizer. As the synthesizer, it has no lock: one
 * thread uses all of it. Full description: doc/internals/audio.md */
#ifndef AUDIO_MIDI_H
#define AUDIO_MIDI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "audio/synth.h"

/* What is kept of a message from F0 to F7, without both. A longer one is skipped. */
#define MIDI_EXCLUSIVE_MAX 59

typedef struct MidiOwn MidiOwn; /* a program's own instrument */

typedef struct {
    uint8_t program;
    bool ours, next_ours; /* the instrument is of our bank; the next one will be */
    uint8_t volume, expression;
    uint8_t bend_range; /* in semitones */
    uint8_t parameter[2]; /* what a "Bn 6" changes; 0, 0: bend_range */
    uint16_t bend; /* 0 to 16383 */
    bool pedal;
    uint32_t waiting[4]; /* a bit for each key that was let go under the pedal */
} MidiChannel;

/* Its address is the owner of its notes, so it stays where it is until midi_end. */
typedef struct {
    uint8_t status; /* the first byte of the message; 0: none */
    uint8_t size;   /* of what came of it after that */
    uint8_t data[MIDI_EXCLUSIVE_MAX];
    MidiChannel channel[16];
    MidiOwn *own;
} Midi;

void midi_init(Midi *midi);

/* Any bytes, cut anywhere. What isn't understood is skipped. */
void midi_take(Midi *midi, Synth *synth, const void *bytes, size_t size);

/* Lets all its notes go: they fade without it. Those that never would are stopped. */
void midi_end(Midi *midi, Synth *synth);

/* The message that hands over a program's own instrument. */
#define MIDI_INSTRUMENT_SIZE 61
#define MIDI_INSTRUMENT 1 /* kind; number: 0 to 127 */
#define MIDI_DRUM 2       /* number: its key */
void instrument_to_midi(uint8_t kind, uint8_t number, const Instrument *instrument,
                        uint8_t to[MIDI_INSTRUMENT_SIZE]);

#endif

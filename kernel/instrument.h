/* An instrument of the synthesizer, and the MIDI message with which a program hands over its own, for the
 * kernel and programs. Programs have no C library, so this needs none. Full description:
 * doc/internals/audio.md */
#ifndef INSTRUMENT_H
#define INSTRUMENT_H

#include <stddef.h>
#include <stdint.h>

/* Two waves that bend one another, or are added up. In the order of a .sbi file: each pair is first
 * the wave that bends (modulator), then the one that is heard (carrier). */
typedef struct {
    uint8_t flags[2];           /* WAVE_..., and in bits 0-3 the multiple of the note's frequency */
    uint8_t level[2];           /* bits 6-7 quieter when high; 0-5 how much quieter, in 0.75 dB */
    uint8_t attack_decay[2];    /* attack in the upper 4 bits; 0 never moves, 15 is the fastest */
    uint8_t sustain_release[2]; /* sustain in the upper 4 bits, in 3 dB */
    uint8_t wave[2];            /* 0 to 7, AdLib's; WAVE_NOISE */
    uint8_t feedback;           /* bits 1-3 how much the first bends itself; WAVES_ADDED */
    int8_t offset;              /* semitones */
} Half;

/* Bits of flags. */
#define WAVE_TREMOLO 0x80
#define WAVE_VIBRATO 0x40
#define WAVE_HOLDS 0x20            /* stays at the sustain level until the note is let go */
#define WAVE_FASTER_WHEN_HIGH 0x10 /* the envelope */

#define WAVE_NOISE 8
#define WAVES_ADDED 0x01 /* bit of feedback: added up, not bent */

/* The 27 bytes of a program's own instrument, without gaps. */
typedef struct {
    uint8_t kind; /* INSTRUMENT_DOUBLE, INSTRUMENT_FIXED */
    uint8_t note; /* with INSTRUMENT_FIXED: always this one */
    uint8_t tune; /* of the second half, in 1/64 of a semitone; TUNE_NONE: none */
    Half half[2];
} Instrument;

/* Bits of kind. */
#define INSTRUMENT_DOUBLE 0x01 /* both halves play */
#define INSTRUMENT_FIXED 0x02

#define TUNE_NONE 128

/* The message that hands over a program's own instrument. */
#define MIDI_INSTRUMENT_SIZE 61
#define MIDI_INSTRUMENT 1 /* kind; number: 0 to 127 */
#define MIDI_DRUM 2       /* number: its key */

/* Only fills in the message: the program writes it, to /dev/audio/midi or into a .mid file. */
static inline void instrument_to_midi(uint8_t kind, uint8_t number, const Instrument *instrument,
                                      uint8_t to[MIDI_INSTRUMENT_SIZE])
{
    /* 7D: the maker number for non-commercial use; "2H": ours. */
    const uint8_t header[] = { 0xf0, 0x7d, '2', 'H', kind, number };
    const uint8_t *bytes = (const uint8_t *)instrument;

    for (size_t i = 0; i < sizeof header; i++)
        *to++ = header[i];
    for (size_t i = 0; i < sizeof *instrument; i++) {
        *to++ = bytes[i] >> 4;
        *to++ = bytes[i] & 15;
    }
    *to = 0xf7;
}

#endif

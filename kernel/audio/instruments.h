/* The ready-made instruments. Their list: doc/internals/audio.md */
#ifndef AUDIO_INSTRUMENTS_H
#define AUDIO_INSTRUMENTS_H

#include "audio/synth.h"

/* The keys of MIDI's drums. */
#define DRUM_FIRST 35
#define DRUM_LAST 81

/* Freedoom's, in instruments.c, which scripts/instruments.py makes. */
extern const Instrument midi_instruments[128];
extern const Instrument midi_drums[DRUM_LAST - DRUM_FIRST + 1];

/* Ours, in our-instruments.c. */
#define OUR_INSTRUMENTS 1
extern const Instrument our_instruments[OUR_INSTRUMENTS]; /* bank 1; the first is the beep */
extern const Instrument our_cabasa;                       /* drum 69, which Freedoom lacks */

#endif

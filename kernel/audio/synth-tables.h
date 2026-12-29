/* The two tables of the synthesizer. Only for synth.c. */
#ifndef AUDIO_SYNTH_TABLES_H
#define AUDIO_SYNTH_TABLES_H

#include <stdint.h>

/* How quiet each point of the first quarter of a sine is: each 256 halve it. */
extern const uint16_t sine_quietness[256];

/* The other way: from quietness 0 to 255 to 32768 down to 16428. */
extern const uint16_t power[256];

#endif

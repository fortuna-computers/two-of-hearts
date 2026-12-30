/* The streams of /dev/audio/data: each open one has its header, its buffer and its conversion to what
 * the speaker plays.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_SAMPLES_H
#define AUDIO_SAMPLES_H

#include <stdbool.h>
#include <stdint.h>

#include "resolver/resource.h"

/* How many are open. Those that only play to their end don't count. With audio_lock. */
extern unsigned samples_streams;

/* Takes the memory for all the streams, but their buffers. Before any other; with audio_lock,
 * once there are threads. False: there is none. */
bool samples_prepare(void);

/* A new stream. ERROR_TOO_MANY_OPEN. */
Error samples_open(Resource **resource);

/* ---- For the thread ---- */

/* Is there anything to play? With audio_lock. */
bool samples_waiting(void);

/* Adds the next count samples of all streams to sum, at this rate. True: there were some. */
bool samples_add(int32_t *sum, unsigned count, unsigned rate);

#endif

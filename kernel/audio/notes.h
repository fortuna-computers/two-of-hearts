/* The streams of /dev/audio/midi: each open one has a queue for the bytes that programs write, and what
 * midi.h keeps of them. All of them play on one synthesizer, which only the thread touches.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_NOTES_H
#define AUDIO_NOTES_H

#include <stdbool.h>
#include <stdint.h>

#include "resolver/resource.h"

/* How many sound, those that fade included, as of the last piece. With audio_lock. */
extern unsigned notes_sounding;

/* How many streams are open. With audio_lock. */
extern unsigned notes_streams;

/* Takes the memory for the synthesizer and all the streams. Before any other; with
 * audio_lock, once there are threads. False: there is none. */
bool notes_prepare(void);

/* A new stream. ERROR_TOO_MANY_OPEN. */
Error notes_open(Resource **resource);

/* A note to try an instrument by ear: MIDI's, or NOTES_BEEP. It is let go after ms, at least 1.
 * ERROR_TOO_MANY_OPEN: NOTES_TRIED_MOST sound. */
#define NOTES_BEEP 128
#define NOTES_TRIED_MOST 8
Error notes_try(uint8_t instrument, uint8_t key, unsigned ms);
Error notes_try_drum(uint8_t key);

/* ---- For the thread ---- */

/* Plays what was written until now, at this rate. True: there are notes that sound. */
bool notes_take(unsigned rate);

/* The same, and then adds the next count samples of all notes to sum. */
bool notes_add(int32_t *sum, unsigned count, unsigned rate);

#endif

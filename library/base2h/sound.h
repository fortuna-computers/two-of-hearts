/* base2h: sound. Full description: doc/developer/b2h-sound.md
 *
 * Samples and notes that a program makes, the computer's volume and a beep. What isn't here, such as drums, is written
 * to /dev/audio/midi with res2h. */
#ifndef BASE2H_SOUND_H
#define BASE2H_SOUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "instruments.h"
#include "program-types.h" /* Handle, FOREVER */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* ---- Samples ---- */

/* A stream of samples that is being played. */
typedef struct B2hSound B2hSound;

/* rate: 8,000 to 48,000. channels: 1 or 2. bits: 8 (unsigned) or 16 (signed). Else ERROR_SOUND_FORMAT.
 * ERROR_TOO_MANY_OPEN: 8 play. After an error *sound is NULL. */
Error b2h_sound_open(int rate, int channels, int bits, B2hSound **sound);

/* size is in bytes, with the samples of both channels in turn. It returns when they are in: the computer holds 200 ms.
 * ERROR_TIME_LIMIT and ERROR_INTERRUPTED don't say how much went in: write whole samples, and use FOREVER unless the
 * sound may be cut. */
Error b2h_sound_write(B2hSound *sound, const void *samples, size_t size, uint32_t limit_ms);

/* What was written still plays. NULL does nothing. */
void b2h_sound_close(B2hSound *sound);

/* For res2h_wait, with WAIT_WRITE. */
Handle *b2h_sound_handle(B2hSound *sound);

/* ---- Notes ---- */

/* Notes that are being played, of one instrument at a time. At first the piano. */
typedef struct B2hNotes B2hNotes;

Error b2h_sound_notes_open(B2hNotes **notes); /* ERROR_TOO_MANY_OPEN: 8 are open */

/* Of the next notes. */
Error b2h_sound_notes_instrument(B2hNotes *notes, B2hInstrument instrument);

/* note: 0 to 127, and 60 is middle C. strength: 1 to 127. Else ERROR_BAD_REQUEST. */
Error b2h_sound_notes_play(B2hNotes *notes, int note, int strength);

/* It fades, as its instrument does. */
Error b2h_sound_notes_let_go(B2hNotes *notes, int note);

/* Lets all the notes go. NULL does nothing. */
void b2h_sound_notes_close(B2hNotes *notes);

/* ---- The volume, the whole computer's ---- */

/* 0 to 100. Else ERROR_BAD_REQUEST. */
Error b2h_sound_get_volume(int *volume);
Error b2h_sound_set_volume(int volume);

/* Silence, without losing the volume. */
Error b2h_sound_mute(bool mute);

/* A short beep. It never waits, and goes on after the program ends. */
Error b2h_sound_beep(void);

#pragma GCC visibility pop

#endif

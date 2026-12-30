/* A beep, for programs. Full description: doc/internals/audio.md */
#ifndef BEEP_H
#define BEEP_H

#include "error.h"

/* A short beep, mixed with what else plays. It never waits, and the beep goes on after the program ends.
 * ERROR_TOO_MANY_OPEN: 8 streams of notes are open. Most programs can ignore the error. */
Error beep(void);

#endif

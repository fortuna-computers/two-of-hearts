/* The ES8311, the sound chip (codec) on the I2C bus: only its registers. For sound.c.
 * Full description: doc/internals/nano.md "Sound" */
#ifndef ES8311_H
#define ES8311_H

#include "error.h"

/* Sets it up for 16 bits at 48,000 samples a second, with a master clock of 256 times that, which
 * must be running already. ERROR_NO_ANSWER, with a line in the log, if it isn't there. */
Error es8311_start(void);

/* From 0 (silent) to 100 (0 dB), evenly in dB. */
Error es8311_set_volume(unsigned volume);

#endif

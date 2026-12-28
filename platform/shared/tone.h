/* The tone of the action "tone" of both sound drivers: 1 kHz, a quarter of the full scale. */
#ifndef TONE_H
#define TONE_H

#include <stdint.h>

#define TONE_MS 500

/* Fills count samples, at 48,000 a second, starting at zero. After a multiple of 48 it can go on
 * with another piece, or with the same one again. */
void tone_fill(int16_t *samples, unsigned count);

#endif

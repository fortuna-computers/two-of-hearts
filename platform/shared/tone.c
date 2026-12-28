#include "tone.h"

#define TURN 48
#define QUARTER (TURN / 4)

void tone_fill(int16_t *samples, unsigned count)
{
    /* 8192 * sin(i / 48 turns) */
    static const int16_t sine[QUARTER + 1] = { 0,    1069, 2120, 3135, 4096, 4987, 5793,
                                               6499, 7094, 7568, 7913, 8122, 8192 };

    for (unsigned i = 0; i < count; i++) {
        unsigned at = i % (TURN / 2);
        int16_t height = sine[at <= QUARTER ? at : TURN / 2 - at];

        samples[i] = i % TURN < TURN / 2 ? height : (int16_t)-height;
    }
}

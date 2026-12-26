/* In place of speaker.c when the emulator is built without SDL3. */
#include "pc.h"

void speaker_init(void) {}
void speaker_start(void) {}
void speaker_stop(void) {}

void speaker_play(const int16_t *samples, unsigned count)
{
    (void)samples;
    (void)count;
}

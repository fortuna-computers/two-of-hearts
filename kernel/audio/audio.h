/* The module `audio`: /dev/audio, where programs write what they want to be heard. This header is for the
 * files of the module itself.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_H
#define AUDIO_H

#include "platform.h"

/* Registers /dev/audio, the part "audio" and the module of the devices "sound". Before drivers_start. */
void audio_init(void);

/* Covers all that the module has, but for what only its thread uses. Never held during a call to the
 * driver. */
extern Lock audio_lock;

/* There may be something to play. Also with audio_lock held. */
void audio_wake(void);

#endif

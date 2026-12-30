/* The module `audio`: /dev/audio, where programs write what they want to be heard. This header is for the
 * files of the module itself.
 * Full description: doc/internals/audio.md */
#ifndef AUDIO_H
#define AUDIO_H

#include <stdbool.h>

#include "devices/sound.h"
#include "part.h"
#include "platform.h"
#include "resolver/resource.h"

/* Registers /dev/audio, the part "audio" and the module of the devices "sound". Before drivers_start. */
void audio_init(void);

/* Covers all that the module has, but for what only its thread uses. Never held during a call to the
 * driver. */
extern Lock audio_lock;

/* There may be something to play. Also with audio_lock held. */
void audio_wake(void);

/* The format of the speaker that is there. ERROR_GONE: there is none. Calls the driver, so without
 * audio_lock. */
Error audio_describe_speaker(SoundInfo *info);

/* ---- settings.c: the volume and /dev/audio/settings ---- */

/* Before settings_start. */
void audio_settings_init(void);

/* As the user chose them, the volume from 0 to 100. With audio_lock. */
extern unsigned audio_volume;
extern bool audio_mute;

/* What the driver should have: the volume, or 0 with mute. With audio_lock. */
unsigned audio_loudness(void);

Error audio_open_settings(Resource **resource);

/* A button or knob of the speaker changed the volume, which ends mute. With audio_lock. */
void audio_volume_turned(unsigned volume);

/* For the values of the part: nothing is saved. */
Error audio_change_volume(const ValueData *to);
Error audio_change_mute(const ValueData *to);

#endif

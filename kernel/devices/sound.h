/* Sound: plays one finished stream of 16-bit samples.
 * Full description: doc/internals/drivers.md */
#ifndef DEVICES_SOUND_H
#define DEVICES_SOUND_H

#include "driver.h"

typedef struct {
    unsigned rate;          /* samples per second: 48,000 on the Nano */
    unsigned channels;      /* 1 or 2; 1 on the Nano */
    unsigned piece_samples; /* samples in a piece, per channel: 240 on the Nano (5 ms) */
    unsigned pieces;        /* how many pieces the driver holds: 6 on the Nano (30 ms) */
} SoundInfo;

/* ---- Filled in by the driver ---- */
typedef struct {
    Driver common;
    Error (*describe)(Device *, SoundInfo *);
    Error (*set_playing)(Device *, bool playing);
    Error (*play)(Device *, const int16_t *piece);
    Error (*set_volume)(Device *, unsigned volume);
} SoundDriver;

/* ---- Filled in by the module ---- */
typedef struct {
    DeviceEvents common;
    void (*finished_event)(Device *);
    void (*gap_event)(Device *, unsigned samples);
    void (*volume_changed_event)(Device *, unsigned volume);
} SoundEvents;

/* ---- Calls: from the module to the driver ---- */

/* Gets the format the device wants. It never changes while the device exists. */
static inline Error sound_describe(Device *d, SoundInfo *info)
{
    return DEVICE_CALL(SoundDriver, d, describe, (d, info));
}

/* Starts or stops playing, and switches the speaker's amplifier on or off. Stopping is
 * immediate: pieces not played yet are dropped, each with its sound_finished_event. */
static inline Error sound_set_playing(Device *d, bool playing)
{
    return DEVICE_CALL(SoundDriver, d, set_playing, (d, playing));
}

/* Hands over the next piece, and returns at once. A piece has piece_samples samples per
 * channel; with 2 channels, left and right alternate. It must stay untouched until its
 * sound_finished_event. ERROR_BAD_REQUEST if not playing, or if the driver already holds
 * all the pieces it can. */
static inline Error sound_play(Device *d, const int16_t *piece)
{
    return DEVICE_CALL(SoundDriver, d, play, (d, piece));
}

/* Sets the volume, from 0 (silent) to 100. Works also while not playing. */
static inline Error sound_set_volume(Device *d, unsigned volume)
{
    return DEVICE_CALL(SoundDriver, d, set_volume, (d, volume));
}

/* ---- Events: from the driver to the module ---- */

/* Possibly in an interrupt. The oldest piece has ended, and its memory is free again. Comes
 * exactly once for each piece accepted, in order, unless the device goes away. */
static inline void sound_finished_event(Device *d)
{
    DEVICE_EVENT(SoundEvents, d, finished_event, (d));
}

/* Possibly in an interrupt. No piece was ready in time, so this many samples of silence were
 * played instead. */
static inline void sound_gap_event(Device *d, unsigned samples)
{
    DEVICE_EVENT(SoundEvents, d, gap_event, (d, samples));
}

/* From a thread. A button or knob on the device changed the volume. Not sent for
 * sound_set_volume. */
static inline void sound_volume_changed_event(Device *d, unsigned volume)
{
    DEVICE_EVENT(SoundEvents, d, volume_changed_event, (d, volume));
}

#endif

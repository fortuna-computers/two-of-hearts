/* /dev/screen/frames: a stream that says when a new frame starts.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_FRAMES_H
#define SCREEN_FRAMES_H

#include "screen/screen.h"

/* Only the frames of this screen count; NULL: none. With screen_lock. */
void frames_come_from(Device *d);

/* For frame_event, also in an interrupt. True: wake the thread that calls frames_tell. */
bool frames_count(Device *d);

/* Wakes who waits for a frame. False: none has come since the last time. Only in the thread `screen`. */
bool frames_tell(void);

/* The frames until now no longer count for anybody, since they may have the picture from before a swap. With
 * screen_lock. */
void frames_forget(void);

/* For the folder. With screen_lock. */
Error frames_open(Resource **resource);

#endif

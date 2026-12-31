/* The VGA signal: one of two, from a picture of one byte per pixel and 256 colors. The processor
 * looks the colors up a few lines ahead of the monitor, in an interrupt on core 1. It knows nothing
 * of devices: graphics.c is the driver. From threads only, one call at a time.
 * Full description: doc/internals/nano.md "Graphics" */
#ifndef NANO_VIDEO_H
#define NANO_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"
#include "platform.h"

typedef enum { VIDEO_960X540, VIDEO_800X600 } VideoSignal;

#define VIDEO_COLORS 256

/* Since video_new_picture, without the first 2 frames, nor those after a start. */
typedef struct {
    unsigned frames;         /* complete ones */
    unsigned lost_frames;    /* some of their lines weren't made */
    unsigned late_buffers;   /* groups of lines that weren't ready in time */
    unsigned slowest_buffer; /* in % of the time that it had */
} VideoCounts;

/* Once, before the others. */
void video_init(void);

/* Starts the signal, with what video_new_picture gave, which comes before. On an error, which is in
 * the log, there is no signal. */
Error video_start(VideoSignal signal);

/* Ends the signal, with all its pins at 0 V. Also if there was none. The picture isn't read after
 * it returns. */
void video_stop(void);

/* Woken at each frame, once it has taken the changes below. NULL: nobody. */
void video_set_listener(Thread *t);

/* How many frames have begun, since the computer started. */
unsigned video_frame(void);

/* ---- From the next frame on. All the changes made before it count ---- */

/* Another picture, with all colors black. */
void video_new_picture(const uint8_t *picture);

/* Another picture, with the same colors. */
void video_show(const uint8_t *picture);

/* As 0x0RGB. */
void video_set_colors(unsigned first, unsigned count, const uint16_t *colors);

/* No frame has taken the last change yet. */
bool video_change_waits(void);

/* ---- How it is going ---- */

void video_read_counts(VideoCounts *out);

/* The picture isn't in its place, and stays so until the signal is started again. */
bool video_is_shifted(void);

/* Only for the test: the picture seems shifted from the next frame on. */
void video_pretend_shifted(void);

#endif

/* The VGA signal: one of two, from a picture of one byte per pixel and 256 colors, or from a grid of
 * characters. The processor looks the colors up, or draws the characters, a few lines ahead of the
 * monitor, in an interrupt on core 1. It knows nothing
 * of devices: graphics.c is the driver. From threads only, one call at a time.
 * Full description: doc/internals/nano.md "Graphics" */
#ifndef NANO_VIDEO_H
#define NANO_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#include "error.h"
#include "platform.h"
#include "text-grid.h"

typedef enum { VIDEO_960X540, VIDEO_800X600 } VideoSignal;

#define VIDEO_COLORS 256

/* Since video_new_picture, without the first 2 frames, nor those after a start. */
typedef struct {
    unsigned frames;         /* complete ones */
    unsigned lost_frames;    /* some of their lines weren't made */
    unsigned late_buffers;   /* groups of lines that weren't ready in time */
    unsigned slowest_buffer; /* in % of the time that it had */
} VideoCounts;

/* Once, before the others. The palette is VIDEO_COLORS colors, 0x0RGB, which each frame reads as it
 * begins, for ever: anybody may write there. */
void video_init(uint16_t *palette);

/* Starts the signal, with what video_new_picture gave, which comes before. On an error, which is in
 * the log, there is no signal. */
Error video_start(VideoSignal signal);

/* Ends the signal, with all its pins at 0 V. Also if there was none. The picture isn't read after
 * it returns. */
void video_stop(void);

/* Whether there is a signal, and which. False while it starts or ends. Takes no lock, and also works after a
 * kernel crash. */
bool video_runs(VideoSignal *which);

/* Woken at each frame, once it has taken the changes below. NULL: nobody. */
void video_set_listener(Thread *t);

/* How many frames have begun, since the computer started. */
unsigned video_frame(void);

/* ---- From the next frame on. All the changes made before it count ---- */

/* Another picture, with no text, and the counts from zero. */
void video_new_picture(const uint8_t *picture);

/* Another picture, and nothing else. */
void video_show(const uint8_t *picture);

/* As 0x0RGB. Writes in the palette, and counts as a change for video_change_waits. */
void video_set_colors(unsigned first, unsigned count, const uint16_t *colors);

/* The characters in place of the picture, whose changes then count once it is back. The grid is
 * copied, but not its cells: a change of them shows at once, perhaps only half of it for one frame.
 * Its cursor blinks from here on, beginning lit. NULL: the picture again. */
void video_show_text(const TextGrid *grid);

/* No frame has taken the last change of the picture yet. Those of the text don't count, or a
 * cursor that moves all the time could hide every frame from who waits for one. */
bool video_change_waits(void);

/* ---- How it is going ---- */

void video_read_counts(VideoCounts *out);

/* The picture isn't in its place, and stays so until the signal is started again. */
bool video_is_shifted(void);

/* Only for the test: the picture seems shifted from the next frame on. */
void video_pretend_shifted(void);

#endif

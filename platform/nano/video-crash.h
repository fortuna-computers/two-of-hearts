/* Starts the video again after a kernel crash, with the registers only: from then on the DMA sends
 * one picture for ever, with no processor and no interrupt. Uses no driver, lock, memory or log.
 * The clock, the timings and the sync pins stay as video.c left them, so there must be a signal
 * (video_runs). Measured by bringup/vga-crash (.claude/modules/kernel/video.md, 14.8.1).
 * Full description: doc/internals/nano.md "Graphics" */
#ifndef NANO_VIDEO_CRASH_H
#define NANO_VIDEO_CRASH_H

#include <stddef.h>
#include <stdint.h>

#define VIDEO_CRASH_MAX_SIZE (960 * 540) /* bytes, one per pixel */
#define VIDEO_CRASH_ALIGNMENT 128        /* of the picture; the longest cache line */

/* Only after threads_freeze. picture is in the PSRAM, one byte per pixel (video_crash_color). Can be
 * called again. NULL, or what failed, with the register's name. */
const char *video_crash_start(const uint8_t *picture, size_t size);

/* After a change in the picture: from the cache to the memory, where the DMA reads it. */
void video_crash_write_back(const uint8_t *from, size_t size);

/* The byte of a color, 0x0RGB: 00RRGGBB. Exact for the levels 0, 5, A and F, the only ones there are. */
uint8_t video_crash_color(uint16_t rgb);

#endif

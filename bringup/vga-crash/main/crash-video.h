// Starts the video again after a kernel crash, with the registers only, so that the DMA sends one
// picture for ever with no CPU and no interrupt. Uses no driver, lock, memory or log.
//
// The video must have been started before by IDF's RGB driver: its clock, timings and sync pins
// stay as they are.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define CRASH_VIDEO_MAX_SIZE (960 * 540) // bytes, one per pixel
#define CRASH_VIDEO_ALIGNMENT 128        // of the picture; the longest cache line

// The other core must be stalled and the interrupts of this one masked. `picture` is in PSRAM, one
// byte per pixel (crash_video_color). Can be called again.
// Returns NULL, or what failed, with the register's name.
const char *crash_video_start(const uint8_t *picture, size_t size);

// After a change in the picture: from the cache to the memory, where the DMA reads it.
void crash_video_write_back(const uint8_t *from, size_t size);

// The byte of a 12-bit color, 0x0RGB: 00RRGGBB. Exact for the levels 0, 5, A and F, and the only
// ones there are.
uint8_t crash_video_color(uint16_t rgb);

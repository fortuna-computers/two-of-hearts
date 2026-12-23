// 800x600 video from a framebuffer of palette indexes. The CPU looks up the colors of a few
// lines at a time, into two small buffers that the DMA sends in turns.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SCREEN_W 800
#define SCREEN_H 600

// The whole line and frame, with their blanking, in pixels and lines.
#define LINE_TOTAL 1056
#define FRAME_TOTAL 628

#define BUFFER_LINES 10
#define VIDEO_CORE 1

#define PALETTE_SIZE 256

// The most of its time that a buffer may use.
#define MAX_USED_PERCENT 90

// Starts the video, all black until a palette is set. The color pins must still be routed.
bool video_start(const uint8_t *framebuffer);

// Shows 12-bit colors (0x0RGB) from the next frame on. Returns when they are in use, so
// calling it in a loop changes the palette once per frame.
void video_set_palette(const uint16_t colors[PALETTE_SIZE]);

void video_wait_frames(int frames);

// Times every buffer for some seconds and prints the report. True if no frame was lost and
// every buffer was ready within MAX_USED_PERCENT of its time.
bool video_measure(int seconds);

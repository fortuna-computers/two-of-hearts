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

#define BUFFER_LINES 10 // with 20, a framebuffer in internal RAM no longer fits
#define VIDEO_CORE 1

#define PALETTE_SIZE 256

// The most of its time that a buffer may use.
#define MAX_USED_PERCENT 90

// A rectangle with its own palette. Its edges fall in the middle of a word on purpose.
#define WINDOW_X 81
#define WINDOW_Y 60
#define WINDOW_W 640
#define WINDOW_H 480

// Starts the video, all black until a palette is set. The color pins must still be routed.
bool video_start(const uint8_t *framebuffer);

// Creates the panel again, which is the way out when the picture is shifted. The color pins
// must be routed again.
bool video_restart(void);

// The next three take effect in the next frame, and return when they have, so calling one in
// a loop changes the picture once per frame.
void video_set_framebuffer(const uint8_t *framebuffer);

// 12-bit colors, 0x0RGB.
void video_set_palette(const uint16_t colors[PALETTE_SIZE]);

// The colors inside the window; NULL removes it.
void video_set_window(const uint16_t colors[PALETTE_SIZE]);

void video_wait_frames(int frames);

typedef struct {
    uint32_t frames; // complete ones
    uint32_t lost_frames;
    uint32_t late_buffers;
    uint32_t close_buffers; // in time, but over MAX_USED_PERCENT
    uint32_t worst_used;    // cycles
    uint32_t worst_late;    // how much of that it lost by starting late
    uint32_t worst_frame;   // the complete frame it was in, from 1
    int worst_buffer;
    uint64_t work; // cycles
    int lines_behind; // at the end: how far the picture is from its place, for good
} video_stats_t;

// Times every buffer between the two calls.
void video_begin_measure(void);
video_stats_t video_end_measure(void);

// Prints the measurement on one line, without the line's start. True if no frame was lost and
// every buffer was ready within MAX_USED_PERCENT of its time.
bool video_report(const video_stats_t *stats);

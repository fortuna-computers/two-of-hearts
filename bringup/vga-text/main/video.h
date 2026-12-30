// Video in one of two signals, from a framebuffer of palette indexes or from a grid of
// characters. The CPU makes a few lines at a time, in two small buffers that the DMA sends in turns.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_lcd_panel_rgb.h"

#include "text.h"

typedef struct {
    const char *name;
    lcd_clock_source_t clock;
    uint32_t apll_hz; // only for the APLL
    esp_lcd_rgb_timing_t timing;
} signal_t;

typedef enum { WIDE_SIGNAL, VESA_SIGNAL, SIGNAL_COUNT } signal_id_t;
extern const signal_t signals[SIGNAL_COUNT];

// The largest of each, not of one signal.
#define MAX_SCREEN_W 960
#define MAX_SCREEN_H 600

// The whole line and frame, with their blanking, in pixels and lines.
int signal_line_total(const signal_t *signal);
int signal_frame_total(const signal_t *signal);

#define BUFFER_LINES 10
#define VIDEO_CORE 1

#define PALETTE_SIZE 256

// The most of its time that a buffer may use.
#define MAX_USED_PERCENT 90

// Starts the video, all black until a palette is set. The color pins must still be routed.
// The framebuffer must be large enough for every signal.
bool video_start(const signal_t *signal, const uint8_t *framebuffer);

// Creates the panel again, with this signal and showing the picture. It is also the way out when
// the picture is shifted. The color pins must be routed again.
bool video_restart(const signal_t *signal);

// The next two take effect in the next frame, and return when they have, so calling one in
// a loop changes the picture once per frame.

// 12-bit colors, 0x0RGB.
void video_set_palette(const uint16_t colors[PALETTE_SIZE]);

// Shows the text, made for this signal's size, in place of the picture; NULL for the picture.
void video_show_text(const text_t *text);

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

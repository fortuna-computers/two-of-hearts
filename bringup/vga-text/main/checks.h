// What the firmware checks by itself, without an eye.
#pragma once

#include <stdbool.h>

#include "text.h"
#include "video.h"
#include "wiring.h"

// Makes every line of small known grids and compares each pixel with the font. No video needed.
bool check_lines(const text_memory_t *memory);

// Lights each color line alone and reads the pins. The framebuffer must be all 0, and the picture
// shown.
bool check_signal(const signal_t *signal, const routing_t routing);

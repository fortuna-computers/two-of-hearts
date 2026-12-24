// A neighbor for the video: the other core copying PSRAM, at most without a pause.
#pragma once

#include <limits.h>
#include <stdbool.h>

// Allocates the blocks and creates the task, stopped.
bool load_init(void);

#define LOAD_NONSTOP INT_MAX
void load_start(int max_mb_per_s);

// Returns how much was copied per second since load_start(), in MB (10^6 bytes).
double load_stop(void);

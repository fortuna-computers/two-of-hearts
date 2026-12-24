// A neighbor for the video: the other core working on rectangles in PSRAM, piece by piece
// over the whole screen, at a limited average speed.
#pragma once

#include <stdbool.h>

#include "picture.h"

// Does one piece. False stops the load.
typedef bool (*load_operation_t)(rect_t piece);

// Creates the task, stopped.
bool load_init(void);

// Pieces at the right and bottom edges are smaller when the size doesn't divide the screen's.
void load_start(load_operation_t operation, int piece_w, int piece_h, int max_mb_per_s);

// `mb_per_s` gets how much was done per second since load_start(), in MB (10^6 bytes). False
// if an operation failed.
bool load_stop(double *mb_per_s);

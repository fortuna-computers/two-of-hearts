// The 960x540 picture on the monitor: random colors, the hardest for the palette lookup.
#pragma once

#include <stdbool.h>

#include "video.h"

// Turns LDO 4 on, which also feeds the card, checks the wiring and starts the video.
bool picture_start(void);

// Brings a shifted picture back. Between two measurements.
bool picture_restart(void);

// Prints the measurement. False if a fault could be seen on the monitor.
bool picture_report(const video_stats_t *stats);

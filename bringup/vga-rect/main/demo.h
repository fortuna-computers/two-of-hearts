// A window that moves over a desktop, both kept whole outside the framebuffer.
#pragma once

#include <stdbool.h>

#include "picture.h"

#define DEMO_SCREENS 4

// Draws the two pictures.
bool demo_init(void);

// Moves the window until `stop` says so, asked once per step. Prints how long a step takes and
// what it does to the video, measured over the first seconds. False if a copy failed.
bool demo_run(int screen, const picture_t *framebuffer, bool (*stop)(void));

// The C6's firmware, embedded in this program.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

const uint8_t *image_data(void);
size_t image_size(void);

// Prints what the image is. False, with the reason printed, when it is not a program for the C6.
bool image_check(void);

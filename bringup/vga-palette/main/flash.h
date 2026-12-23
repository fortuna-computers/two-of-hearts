// Writes to a part of the flash that nothing uses, and leaves it erased as it was.
#pragma once

#include <stdbool.h>

// Writes, reads back and erases, and prints the times. False, with the reason printed, if the
// place is not empty, which leaves it untouched, or if something fails.
bool flash_exercise(void);

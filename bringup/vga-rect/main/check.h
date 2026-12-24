// Whether the copies by DMA and the fills by PPA change the right pixels and no other.
#pragma once

#include <stdbool.h>

// Uses pictures of its own. A scroll that comes out wrong is only reported.
bool check_rects(void);

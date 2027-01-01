/* base2h: random bytes. Full description: doc/developer/b2h-random.md */
#ifndef BASE2H_RANDOM_H
#define BASE2H_RANDOM_H

#include <stddef.h>

#include "error.h"

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* Fills all of it. After an error what is in `to` isn't to be used. */
Error b2h_random(void *to, size_t size);

#pragma GCC visibility pop

#endif

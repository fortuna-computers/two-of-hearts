/* The kernel's errors as those of errno. Full description: doc/internals/c-library.md */
#ifndef C_ERRORS_H
#define C_ERRORS_H

#include "error.h"

/* OK is 0. Any other, also one that this library doesn't know, is a number of <errno.h>. */
int error_to_errno(Error e);

#endif

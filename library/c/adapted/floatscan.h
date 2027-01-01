/* musl's src/internal/floatscan.h. Changed: double in place of long double. */
#ifndef FLOATSCAN_H
#define FLOATSCAN_H

#include <stdio.h>

hidden double __floatscan(FILE *, int, int);

#endif

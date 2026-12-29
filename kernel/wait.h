/* What the call res_wait gets. Programs include it too. Full description: doc/internals/calls.md */
#ifndef WAIT_H
#define WAIT_H

#include <stdbool.h>

#include "process-start.h" /* Handle */
#include "stream.h"        /* WaitFor */

#define WAIT_MOST 64

typedef struct {
    Handle *handle; /* HANDLE(x), of a Stream */
    WaitFor wanted;
    bool ready; /* filled in */
} Wait;

#endif

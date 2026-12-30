/* Opens that take long, such as a connection. Only for the resolver. */
#ifndef OPEN_WAIT_H
#define OPEN_WAIT_H

#include "resolver.h"

/* Waits until the module says that this open has finished, or why it failed. Never waits if the resource has no
 * `opened`. ERROR_TIME_LIMIT, ERROR_STOPPED, ERROR_INTERRUPTED, ERROR_GONE. It stays open: after an error too, who called
 * closes it. The limit is as in stream.h. */
Error open_wait(OpenResource *open, uint32_t limit_ms);

#endif

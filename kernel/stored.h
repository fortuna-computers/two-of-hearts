/* The computer's NVRAM, for the modules of the kernel. A device type has only one module, and several need this one.
 * Full description: doc/internals/stored.md */
#ifndef STORED_H
#define STORED_H

#include <stddef.h>

#include "error.h"

/* As those of devices/nvram.h, on the computer's NVRAM, and tried again if the driver had to be restarted.
 * ERROR_GONE without one. From threads only. */
Error stored_get(const char *name, void *to, size_t size, size_t *got);
Error stored_set(const char *name, const void *from, size_t size);
Error stored_remove(const char *name);

/* MODULE has the kernel call it. */
void stored_init(void);

#endif

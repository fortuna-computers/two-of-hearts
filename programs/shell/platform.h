/* What kshell's editor.c uses of the kernel's platform.h, for the shell. */
#ifndef SHELL_PLATFORM_H
#define SHELL_PLATFORM_H

#include <stdint.h>
#include <stdlib.h>

#define mem_alloc malloc
#define mem_free free

/* malloc itself says when there is too little: the kernel keeps its part. */
#define MEMORY_KEPT_FREE 0
#define mem_free_size() SIZE_MAX

#endif

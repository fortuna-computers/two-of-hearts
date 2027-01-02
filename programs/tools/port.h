/* Before all others' code in programs/tools.mk: what differs here from a usual Unix. */
#ifndef TOOLS_PORT_H
#define TOOLS_PORT_H

#include <limits.h>

/* The kernel's limit. musl's 4096 would take most of a stack of 64 KB in functions that have several paths. */
#undef PATH_MAX
#define PATH_MAX 1024

/* What `bc -l` reads. Those for the PC's Linux have it from the Makefile. */
#ifndef BC_LIBRARY
#define BC_LIBRARY "/rom/lib/bc.library"
#endif

#endif

/* What the call res_info gives. Programs include it too. Full description: doc/internals/calls.md */
#ifndef RESOURCE_INFO_H
#define RESOURCE_INFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "resolver/resource.h" /* ResourceType */

/* The kernel's own is Details, which may change without the programs. */
typedef struct {
    ResourceType type;
    uint64_t size;   /* bytes; 0 for what has none */
    int64_t changed; /* microseconds since 1970, UTC; 0 if not a file or folder */
    bool executable, read_only;
    uint64_t id, device; /* together: which file or folder it is. 0: none */
    char *path;          /* before: the program's memory for the path that it was opened with, or NULL */
    size_t path_size;    /* before: how much fits there. After: what the path and its zero need */
} ResourceInfo;

#endif

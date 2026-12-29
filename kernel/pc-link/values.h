/* The arguments and results of the calls over the PC link, as a list of values without anything between
 * them. Only calculates: no memory of its own, no lock.
 * The letters of a list, and how each is written: doc/internals/pc-link.md, "Requests" */
#ifndef VALUES_H
#define VALUES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef union {
    int64_t number; /* n */
    double decimal; /* d */
    const char *text; /* t. To write, NULL is an empty one */
    struct {
        const void *at;
        size_t size;
    } data; /* b */
    struct {
        const int64_t *at;
        size_t count;
    } numbers; /* N */
    struct {
        const char *const *at;
        size_t count;
    } texts; /* T */
} LinkValue;

/* False: these bytes aren't exactly the values of `letters`. *memory: what values_read needs. */
bool values_check(const char *letters, const void *from, size_t size, size_t *memory);

/* Only after values_check. Texts and lists are copied to memory, which must be aligned as mem_alloc's; data
 * stays where it is. */
void values_read(const char *letters, const void *from, size_t size, void *memory, LinkValue *values);

/* Returns the size, or 0 if they don't fit in `room`, or if there are none. The data of the first value may
 * already be in its place, 4 bytes after `to`. A value of zeros is 0 or empty. */
size_t values_write(const char *letters, const LinkValue *values, void *to, size_t room);

#endif

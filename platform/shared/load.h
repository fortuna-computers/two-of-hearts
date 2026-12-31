/* Puts a program in memory, for both platforms: each gives the memory, and protects it afterwards. The
 * file comes from outside, so nothing in it is believed before it is checked: not the places, not the
 * sizes. */
#ifndef LOAD_H
#define LOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "elf-check.h"

/* One loaded file. */
typedef struct {
    uintptr_t base; /* add it to the file's addresses. The sums may wrap around */
    size_t count;
    const ElfSegment *segments;
} CodePart;

/* From which address to which the file wants its memory; low is a multiple of alignment.
 * CODE_NOT_A_PROGRAM: a segment makes no sense or lies over another. CODE_NO_MEMORY: far too much. */
CodeStatus load_limits(const CodePart *part, uintptr_t alignment, uintptr_t *low, uintptr_t *high);

/* The address of a function or variable that the program uses and doesn't have, or NULL. */
typedef void *FindOutside(const char *name);

/* Fills in the part's memory, which base says and which can still be written, whole: copies the
 * segments and corrects the addresses in them. find_outside may be NULL: there is nothing outside. False:
 * it isn't a program that can run; the log says why, unless the file is damaged. */
bool load_fill(const char *name, const CodePart *part, const void *file, FindOutside *find_outside);

/* The address of a function that the part has for others, or NULL. After load_fill. */
void *load_find_function(const CodePart *part, const char *name);

#endif

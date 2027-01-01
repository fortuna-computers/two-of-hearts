/* Puts a program and its libraries in memory and connects them, for both platforms: each gives the memory,
 * and protects it afterwards. The files come from outside, so nothing in them is believed before it is
 * checked: not the places, not the sizes. All the files are in one piece of memory, the program first.
 *
 * code_load calls these in their order, and gives up at the first that isn't CODE_OK. The log says why,
 * unless the program itself is damaged. */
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
    uintptr_t hash, symbols, texts; /* the table of its symbols, as addresses of the file. 0: not there */
    char library[sizeof ((CodePosition *)0)->library]; /* as there */
} CodePart;

/* Whether the files are a program and libraries, and how many bytes their CodeParts take. */
CodeStatus load_check(const CodeFile *files, size_t count, size_t *parts_size);

/* Fills in the parts, one for each file, with their segments after the last one. */
void load_parts(const CodeFile *files, size_t count, CodePart *parts);

/* This instruction, which is in the part, as a position in its file. */
CodePosition load_position(const CodePart *part, uintptr_t instruction);

/* The piece of memory. */
typedef struct {
    size_t size;       /* a multiple of the least alignment */
    size_t alignment;  /* of its start */
    uintptr_t entries; /* where the list of the libraries' first functions goes, from the start of the piece */
    size_t entries_size; /* 0: there are no libraries */
} CodeLayout;

/* Decides where each part goes, as if the piece began at 0. Each begins at a multiple of `least`, or of more if
 * its variables ask for it. low, high: from which address to which the program's file wants its memory. */
CodeStatus load_layout(const CodeFile *files, size_t count, CodePart *parts, size_t least,
                       CodeLayout *layout, uintptr_t *low, uintptr_t *high);

/* The address of a function that a file uses and no library has, or NULL. */
typedef void *FindOutside(const char *name);

typedef int CodeEntry(Gate *, const void *start);

/* Fills in the piece, which begins at `start` and can still be written, whole: copies the segments, corrects
 * the addresses in them, and lists the libraries' first functions. find_outside may be NULL: there is nothing
 * outside. entry receives the program's first function. */
CodeStatus load_fill(const CodeFile *files, size_t count, CodePart *parts, const CodeLayout *layout,
                     uintptr_t start, FindOutside *find_outside, CodeEntry **entry);

#endif

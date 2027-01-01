/* base2h: paths in /proc, and streams and blocks without a name. */
#ifndef BASE2H_OWN_H
#define BASE2H_OWN_H

#include "../res2h/res2h.h"

#define PROC_PATH_SIZE 64

/* Adds the digits of a number that is 0 or more. */
void append_number(char *text, int number);

/* "/proc/14" and what follows, such as "/signals". */
void proc_path(char path[PROC_PATH_SIZE], int number, const char *inside);

/* In this program's own `shared`, already without its name there. writer NULL: one handle, which also writes. With
 * memory_lock, since the name is the same each time. */
Error create_unnamed(const StreamOptions *options, Stream **stream, Stream **writer);

/* The same for a block, open for writing. */
Error create_unnamed_block(uint64_t size, Block **block);

#endif

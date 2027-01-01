/* Whether bytes are the start of a module, for the reader that finds the format of a file. Hidden: only inside the
 * library. */
#ifndef MOD_SNIFF_H
#define MOD_SNIFF_H

#include <stdbool.h>
#include <stddef.h>

#define MOD_HEADER_BYTES 1084

/* True if the first `size` bytes of a file, MOD_HEADER_BYTES being enough, start a module that mod.h reads: a known
 * signature at offset 1080. Opens nothing. */
bool mod_sniff(const void *header, size_t size);

#endif

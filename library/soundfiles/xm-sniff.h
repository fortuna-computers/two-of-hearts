/* Whether bytes are the start of an XM, for the reader that finds the format of a file. Hidden: only inside the
 * library. */
#ifndef XM_SNIFF_H
#define XM_SNIFF_H

#include <stdbool.h>
#include <stddef.h>

#define XM_SNIFF_BYTES 60

/* True if the first `size` bytes of a file, XM_SNIFF_BYTES being enough, start an XM of version 1.04, the one that
 * xmfile.h reads. Opens nothing. */
bool xmf_sniff(const void *header, size_t size);

#endif

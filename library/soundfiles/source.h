/* Where the readers of soundfiles read from: a file, or a block of memory. Hidden: only inside the library. */
#ifndef SOURCE_H
#define SOURCE_H

#include "res2h/res2h.h"

typedef struct {
    Stream *file;          /* NULL: memory */
    const uint8_t *memory;
    uint64_t size;
    uint64_t position;     /* of the file, to move only when needed */
} Source;

Error source_open(Source *source, const char *path); /* OPEN_READ; the size by moving to the end */
void source_open_memory(Source *source, const void *from, size_t size);

/* As much as there is from `at`: *got is short only at the end, which isn't an error. After an error it is what came
 * before it. */
Error source_read(Source *source, uint64_t at, void *to, size_t size, size_t *got);

/* All of it, in memory from malloc, and closes the source, also after an error. Over `limit`: ERROR_FILE_TOO_BIG. */
Error source_load(Source *source, size_t limit, uint8_t **to, size_t *size);
void source_close(Source *source); /* also of one that is closed already */

#endif

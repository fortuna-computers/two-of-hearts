/* The text of a database, a file's too, for one Stream or Block that has it open: in memory, and seen by
 * nobody else until it is saved. Only for bytes.c, stream.c and block.c.
 * Full description: doc/internals/database.md "As text" */
#ifndef DRAFT_H
#define DRAFT_H

#include "resolver.h"

typedef struct Draft Draft;

/* The text of what is open, as it is now: a database of a module, or a file, and then who calls is a user of
 * its FileDatabase until after draft_free. how: with OPEN_EMPTY the text begins empty, and is saved also if
 * nobody writes. ERROR_FILE_READ_ONLY: with OPEN_WRITE, and the database can't be changed. After an error
 * *draft is NULL. */
Error draft_open(OpenResource *open, unsigned how, Draft **draft);

/* Without saving. Can be NULL. */
void draft_free(Draft *draft);

/* As the functions of bytes.h with the same names, but they don't look whether the device is there. A
 * change goes in whole or not at all. ERROR_FILE_TOO_BIG: more than DB_TEXT_MAX. */
void draft_read(Draft *draft, uint64_t position, void *to, size_t size, size_t *got);
Error draft_write(Draft *draft, uint64_t *position, const void *from, size_t size, size_t *written);
Error draft_resize(Draft *draft, uint64_t size);
uint64_t draft_size(Draft *draft);

/* Makes the changes that turn the text as it was when opened, or last saved, into the one of now. Nothing
 * if nobody wrote. After an error the draft stays, for another try. bad_line: from 1, for ERROR_BAD_TEXT;
 * otherwise 0. */
Error draft_save(OpenResource *open, Draft *draft, int *bad_line);

#endif

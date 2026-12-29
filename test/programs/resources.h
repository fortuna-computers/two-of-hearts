/* The calls for what is at a path, as functions for the test programs, until there is a library. They
 * are declared, and described, in kernel/stream.h, kernel/block.h and kernel/database.h: a program's
 * Stream *, Block *, Database * or Keys * is only a number, so a wrong one is ERROR_BAD_REQUEST. */
#ifndef PROGRAM_RESOURCES_H
#define PROGRAM_RESOURCES_H

#include "block.h"
#include "database.h"
#include "program.h"
#include "stream.h"

/* What a Stream, Block or Database is for the calls that take any of them. */
#define HANDLE(x) \
    _Generic((x), Stream *: (Handle *)(x), Block *: (Handle *)(x), Database *: (Handle *)(x))

/* What the parent gave with this label. The same each time, and to be closed once; after that, and if it
 * wasn't given, ERROR_NOT_FOUND. ERROR_WRONG_TYPE. After an error it is NULL. */
Error get_inherited_stream(const char *label, Stream **stream);
Error get_inherited_block(const char *label, Block **block);
Error get_inherited_database(const char *label, Database **db);

#endif

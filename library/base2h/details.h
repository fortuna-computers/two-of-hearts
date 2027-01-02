/* base2h: what a folder tells of a thing, value by value. Also compiled into posix.1. */
#ifndef BASE2H_DETAILS_H
#define BASE2H_DETAILS_H

#include "folder.h"

#include "program-types.h" /* DbValue */

/* All but the name, which stays. */
void details_clear(B2hFileInfo *item);

/* Puts one value in the struct. Other fields, such as `to`, have no place in it. */
void details_take(B2hFileInfo *item, const char *field, const DbValue *value);

#endif

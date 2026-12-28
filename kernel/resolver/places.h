/* What is registered, and what is open of it. Only for the resolver. */
#ifndef PLACES_H
#define PLACES_H

#include "part.h"
#include "resolver.h"

/* Opens what is at a clean path ("" is "/"), without following any link. *from is the length of the
 * path of who has it: what is after it is inside the module. */
Error places_open(const char *path, unsigned how, OpenResource **open, size_t *from);

/* The action find: says what is at a path, and where its links lead. */
Error paths_find(Part *part, const ValueData *arguments, char *answer, size_t size);

#endif

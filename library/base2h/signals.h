/* base2h: what the rest of the library asks of the reader of `signals`. */
#ifndef BASE2H_SIGNALS_H
#define BASE2H_SIGNALS_H

#include "process.h"

/* A program that this one starts. With the lock, from before the start until child_started or child_not_started, so
 * that an end that comes at once finds it. NULL: no memory. */
typedef struct Child Child;
Child *child_new(void);
void child_started(Child *child, int number);
void child_not_started(Child *child);

#endif

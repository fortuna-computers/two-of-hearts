/* base2h: what the rest of the library asks of the reader of `signals`. */
#ifndef BASE2H_SIGNALS_H
#define BASE2H_SIGNALS_H

#include "process.h"

/* In the main thread, right after it gave its last lock back: runs the program's function for what came meanwhile. */
void signals_deliver_late(void);

/* Before child_new, without a lock: asks for the memory of some. */
void children_prepare(void);

/* A program that this one starts. With the lock, from before the start until child_started or child_not_started, so
 * that an end that comes at once finds it. NULL: no memory. */
typedef struct Child Child;
Child *child_new(void);
void child_started(Child *child, int number);
void child_not_started(Child *child);

#endif

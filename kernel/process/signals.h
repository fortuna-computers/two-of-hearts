/* /proc/12/signals: "stop", and how the program's children ended. Each program has one from its start, but
 * its memory is taken only for the first message or open. Only for this folder, and the tests.
 * Full description: doc/internals/process.md, "signals" */
#ifndef SIGNALS_H
#define SIGNALS_H

#include "error.h"
#include "handles.h" /* Process */
#include "process.h"
#include "resolver/resource.h"

#define SIGNAL_SIZE 64 /* the largest message */

typedef struct {
    Resource *stream; /* NULL: not needed yet, or the program has ended */
    bool ended;
} Signals;

void signals_init(void);

/* The kernel's own way to send one, in any thread; never waits. "stop" ends a program that hasn't opened its
 * signals. ERROR_GONE: there is no such program. After any other error the message is lost, and the log says
 * so. Without the lock of the list. */
Error process_tell(int number, const char *message);

/* Tells the parent, if it is still there, how this program ended. */
void signals_tell_end(int parent, int number, const ProcessEnd *end);

/* The folder's open. If a thread of the program itself opens it to read, "stop" is a request from then on. */
Error signals_open(Process *process, unsigned how, Resource **resource);

/* Whether a "stop" is there that nobody has read. */
bool signals_has_stop(Process *process);

/* Whether nothing is there to be read. */
bool signals_is_empty(Process *process);

/* The program has ended: who has it open gets ERROR_GONE. */
void signals_end(Process *process);

/* The same, but its next message or open begins with new ones, which are empty. */
void signals_empty(Process *process);

#endif

/* base2h: the messages for this program, such as "stop". Full description: doc/developer/b2h-signal.md */
#ifndef BASE2H_SIGNAL_H
#define BASE2H_SIGNAL_H

#include <stdint.h>

#include "error.h"
#include "process.h"
#include "program-types.h" /* Handle, FOREVER */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

typedef enum {
    B2H_SIGNAL_STOP,
    B2H_SIGNAL_CONTINUE, /* this program was paused */
    B2H_SIGNAL_CHILD_ENDED,
    B2H_SIGNAL_CHILD_PAUSED,
    B2H_SIGNAL_CHILD_CONTINUED,
    B2H_SIGNAL_OTHER,
} B2hSignalType;

typedef struct {
    B2hSignalType type;
    B2hEnd child;  /* of the three CHILD ones */
    int sender;    /* 0: the kernel */
    char text[65]; /* as it came */
} B2hSignal;

/* The next one. From the first call on, "stop" no longer ends the program. */
Error b2h_signal_read(B2hSignal *signal, uint32_t limit_ms);

/* For res2h_wait. Before each wait, read with limit 0 until ERROR_TIME_LIMIT. Not to be closed. */
Error b2h_signal_handle(Handle **handle);

/* 1 to 64 bytes. ERROR_TIME_LIMIT: it has too many that it didn't read. */
Error b2h_signal_send(int number, const char *text);

#pragma GCC visibility pop

#endif

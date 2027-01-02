/* What the C library and the POSIX library keep of each thread: res2h.1 has it, and exports it for posix.1. */
#ifndef C_THREAD_RECORD_H
#define C_THREAD_RECORD_H

#include <stdbool.h>

typedef struct {
    int error;   /* its errno */
    void *posix; /* what posix.1 has of it; NULL: nothing. While it has something, no other thread gets this record */
} ThreadRecord;

/* Of the thread that calls, however it was started. Never NULL. */
ThreadRecord *thread_record(void);

/* Whether the kernel still has the thread of this number in this program. Until then it may be on its stack. */
bool thread_exists(int number);

#endif

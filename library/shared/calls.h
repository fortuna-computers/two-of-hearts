/* Kernel calls as functions, for the code of a library: doc/internals/calls.md. */
#ifndef SHARED_CALLS_H
#define SHARED_CALLS_H

#include "gate.h"
#include "stream.h"

static inline Error memory_more(void **address, size_t *size)
{
    return (Error)kernel_call(CALL_MEMORY_MORE, (long)address, (long)size, 0, 0, 0, 0);
}

/* 1 is the main thread. */
static inline int thread_number(void)
{
    return (int)kernel_call(CALL_THREAD_NUMBER, 0, 0, 0, 0, 0, 0);
}

/* A message for the program may end it earlier. */
static inline void sleep_ms(uint32_t ms)
{
    kernel_call(CALL_RES_WAIT, 0, 0, (long)ms, 0, 0, 0); /* res_wait for nothing */
}

/* stream.h describes these three. Its own names are the kernel's functions. */
static inline Error kernel_stream_open(const char *path, unsigned how, Stream **stream, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_OPEN, (long)path, (long)how, (long)stream, (long)limit_ms, 0, 0);
}

static inline Error kernel_stream_read(Stream *stream, void *to, size_t size, size_t *got, uint32_t limit_ms)
{
    return (Error)kernel_call(CALL_STREAM_READ, (long)stream, (long)to, (long)size, (long)got, (long)limit_ms, 0);
}

static inline Error kernel_stream_close(Stream *stream)
{
    return (Error)kernel_call(CALL_STREAM_CLOSE, (long)stream, 0, 0, 0, 0, 0);
}

#endif

/* Kernel calls as functions, for the code of a library: doc/internals/calls.md. */
#ifndef SHARED_CALLS_H
#define SHARED_CALLS_H

#include "error.h"
#include "gate.h"
#include "program-types.h"
#include "resource-info.h"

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

/* kernel/stream.h describes these three. Its own names are the kernel's functions. */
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

/* What an open stream, block or database is. */
static inline Error kernel_res_info(void *handle, ResourceInfo *info)
{
    return (Error)kernel_call(CALL_RES_INFO, (long)handle, (long)info, 0, 0, 0, 0);
}

/* ---- Programs and threads: doc/internals/process.md ---- */

static inline Error process_start(const ProcessDescription *description, int *number)
{
    return (Error)kernel_call(CALL_PROCESS_START, (long)description, (long)number, 0, 0, 0, 0);
}

static inline Error process_replace(const ProcessDescription *description)
{
    return (Error)kernel_call(CALL_PROCESS_REPLACE, (long)description, 0, 0, 0, 0, 0);
}

/* Each message in the program's signals runs this function in the main thread, wherever it is. NULL: no more. */
static inline Error process_on_signal(void (*function)(void))
{
    return (Error)kernel_call(CALL_PROCESS_ON_SIGNAL, (long)function, 0, 0, 0, 0, 0);
}

static inline Error process_register(const char *name)
{
    return (Error)kernel_call(CALL_PROCESS_REGISTER, (long)name, 0, 0, 0, 0, 0);
}

static inline Error thread_start(const char *name, void (*run)(void *), void *data, size_t stack,
                                 int *number)
{
    return (Error)kernel_call(CALL_THREAD_START, (long)name, (long)run, (long)data, (long)stack,
                              (long)number, 0);
}

/* The same, with its stack in this memory of the program, which has `size` bytes. Both are multiples of 16. */
static inline Error thread_start_on(const char *name, void (*run)(void *), void *data, void *memory,
                                    size_t size, int *number)
{
    return (Error)kernel_call(CALL_THREAD_START, (long)name, (long)run, (long)data, (long)size,
                              (long)number, (long)memory);
}

#endif

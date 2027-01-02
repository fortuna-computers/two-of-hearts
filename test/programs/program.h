/* What the test programs may use. They have no C library. */
#ifndef PROGRAM_H
#define PROGRAM_H

#include <stddef.h>
#include <stdint.h>

#include "calls.h"
#include "error.h"
#include "process-start.h"
#include "program-types.h"

/* What start.c gets from the kernel: its only way into it. */
typedef long Gate(long number, long a, long b, long c, long d, long e, long f);

/* Its number, arguments, env and folder. main also gets the arguments, if it has parameters. */
const ProcessStart *process_own(void);

/* Calls the kernel, through the gate. */
long kernel_call(long number, long a, long b, long c, long d, long e, long f);

static inline _Noreturn void program_exit(int result)
{
    kernel_call(CALL_EXIT, result, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

static inline void sleep_ms(uint32_t ms)
{
    kernel_call(CALL_RES_WAIT, 0, 0, (long)ms, 0, 0, 0); /* res_wait for nothing */
}

/* Writes in /dev/log, which the first call opens, and exits with 99 if it can't. In a program with several
 * threads, main must log once before it starts them; LOG("") is enough. */
void log_text(const char *text, size_t size);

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

static inline Error memory_more(void **address, size_t *size)
{
    return (Error)kernel_call(CALL_MEMORY_MORE, (long)address, (long)size, 0, 0, 0, 0);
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

static inline int thread_number(void)
{
    return (int)kernel_call(CALL_THREAD_NUMBER, 0, 0, 0, 0, 0, 0);
}

/* A constant text, without its final zero. */
#define LOG(text) log_text(text, sizeof text - 1)

#endif

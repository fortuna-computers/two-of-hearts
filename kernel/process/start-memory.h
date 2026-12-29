/* The ProcessStart of a program, with its lists and texts, in one piece of memory. */
#ifndef START_MEMORY_H
#define START_MEMORY_H

#include "process.h"

/* Of both functions: args and folder aren't NULL. */

/* The bytes that it takes. Above ARGUMENTS_SIZE it stops counting. */
size_t start_memory_size(const ProcessArguments *arguments);

/* Writes them to `to`, aligned as a pointer. Uses little stack: code_run calls it. */
void start_memory_write(const ProcessArguments *arguments, int number, void *to);

#endif

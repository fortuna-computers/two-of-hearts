/* The tests' only help. Uses nothing but platform.h, so that tests also run on the Nano. */
#ifndef TEST_H
#define TEST_H

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

/* Ends the test; each build has its own (test/build/main.c, test/pc/end.c). */
_Noreturn void test_exit(bool ok);

/* The file of a program of test/programs, such as "answer", in memory; free it with mem_free. If it
 * can't, ends the test. Each platform has its own too (test/pc/program-file.c). */
void *program_file(const char *name, size_t *size);

/* The same for a library of test/libraries, by its whole name, such as "numbers.1". */
void *library_file(const char *name, size_t *size);

extern atomic_int test_failures;

/* Writes on the console. Each build has its own: in the test build it never lands inside a packet
 * of the PC link. */
void test_print(const char *text);

void test_check(bool ok, const char *file, int line, const char *condition);

#define CHECK(condition) test_check((condition), __FILE__, __LINE__, #condition)

/* The limit for what should come soon. Long, so that only what never comes reaches it: on a busy PC
 * a thread may wait seconds for its turn. */
#define SOON_US 60000000u

/* Waits until it is true, but no longer than that. A CHECK must follow. */
#define WAIT_SOON(condition)                                                                \
    for (uint64_t wait_start_us = time_now_us();                                            \
         !(condition) && time_now_us() - wait_start_us < SOON_US;)                          \
    thread_sleep(1)

/* Tells whether all was right, and ends the test. */
_Noreturn void test_end(void);

#endif

/* For the tests of what kshell sees of a program (process_details and the others), also after a crash. */
#ifndef LOOK_TESTS_H
#define LOOK_TESTS_H

#include "program-tests.h"

#include "process/process_internal.h"

#define FILE_PATH "/tmp/file"
#define OTHER_PATH "/tmp/other" /* use-locks.c has it too, and the pipe */
#define LINK_PATH "/shared/link" /* to FILE_PATH */
#define PIPE_PATH "/shared/pipe"

static inline void look_tests_init(void)
{
    program_tests_init("use-locks");
    put_text(FILE_PATH, "hello");
    put_text(OTHER_PATH, "hello");
    create_shared("pipe", "stream", "queue", NULL, 1024);
    create_shared("link", "link", "to", FILE_PATH, 0);
}

/* The next start_program starts this one of test/programs. */
static inline void use_program(const char *name)
{
    mem_free(program);
    program_name = name;
    program = program_file(name, &program_size);
}

static inline ProcessThreadDetails thread_of(int number, int thread)
{
    ProcessThreadDetails details = { 0 };

    CHECK(process_thread_details(number, thread, &details) == LOOK_OK);
    return details;
}

static inline bool waits_for(int number, int thread, ThreadWait wait, const char *path)
{
    ProcessThreadDetails details = thread_of(number, thread);

    return details.wait == wait && strcmp(details.path, path) == 0;
}

static inline bool holder_is(int number, int thread, int holder, int holder_thread)
{
    ProcessThreadDetails details = thread_of(number, thread);

    return details.wait == THREAD_WAITS_LOCK && details.holder == holder &&
           details.holder_thread == holder_thread;
}

/* The locks that a thread has, in any order. */
static inline size_t locks_of(int number, int thread, bool *file, bool *other)
{
    char path[LOOK_PATH_SIZE];
    size_t count = 0;
    LookResult result;

    *file = *other = false;
    for (; (result = process_thread_lock(number, thread, count, path)) == LOOK_OK; count++) {
        *file |= strcmp(path, FILE_PATH) == 0;
        *other |= strcmp(path, OTHER_PATH) == 0;
    }
    CHECK(result == LOOK_NONE);
    return count;
}

/* use-locks, with two locks: its main thread waits for the pipe, and another one for FILE_PATH. */
static inline void start_holder(Started *s)
{
    start_waiting(s, "k", FILE_PATH, LINK_PATH);
    WAIT_SOON(waits_for(s->number, 1, THREAD_WAITS_THING, PIPE_PATH) &&
              waits_for(s->number, 2, THREAD_WAITS_LOCK, LINK_PATH));
    CHECK(waits_for(s->number, 1, THREAD_WAITS_THING, PIPE_PATH));
    CHECK(waits_for(s->number, 2, THREAD_WAITS_LOCK, LINK_PATH));
}

/* use-memory, with two pieces, and the memory that they have. */
static inline size_t start_two_pieces(Started *s)
{
    ProcessDetails details;

    use_program("use-memory");
    start_waiting(s, "t", "", "");
    WAIT_SOON(waits_for(s->number, 1, THREAD_WAITS_TIME, ""));
    CHECK(waits_for(s->number, 1, THREAD_WAITS_TIME, ""));
    CHECK(process_details(s->number, &details) == LOOK_OK && details.pieces == 2);
    CHECK(details.pieces_memory > 0 && details.pieces_memory < details.memory);
    return details.pieces_memory;
}

/* stay-in-library, asleep in its library, which is in IN_LIBRARY. */
#define IN_LIBRARY "/tmp/s" /* as long as stay.1, whose place it takes in the program */

static inline void start_in_library(Started *s)
{
    size_t size;
    void *library = library_file("stay.1", &size);

    put(IN_LIBRARY, library, size);
    mem_free(library);
    use_program("stay-in-library");
    rename_need(program, program_size, "stay.1", IN_LIBRARY);
    start_program(s, "", "", "");
    WAIT_SOON(waits_for(s->number, 1, THREAD_WAITS_TIME, ""));
    CHECK(waits_for(s->number, 1, THREAD_WAITS_TIME, ""));
}

#endif

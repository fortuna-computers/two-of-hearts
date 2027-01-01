/* For the tests of programs with the C library. */
#ifndef C_LIBRARY_TESTS_H
#define C_LIBRARY_TESTS_H

#include "program-tests.h"

static inline void use_program(const char *name)
{
    mem_free(program);
    program_name = name;
    program = program_file(name, &program_size);
}

static inline void test_program(const char *name)
{
    use_program(name);
    check_works("", "", "");
}

/* For a program that starts itself again, from /tmp. */
static inline void use_from_tmp(const char *name)
{
    char path[40];

    use_program(name);
    snprintf(path, sizeof path, "/tmp/%s.prog", name);
    put(path, program, program_size);
}

/* The library stops the program at a mistake. The log has only the innermost function. */
static inline void check_stopped(const char *letter, const char *function)
{
    ProcessEnd end = run_program(letter, NULL, NULL);

    check_crashed(&end, " of res2h.1");
#ifndef ESP_PLATFORM
    check_crashed(&end, function);
#else
    (void)function;
#endif
}

/* From the start of a program to its end, the average of these times. */
static inline unsigned time_program(const char *name, const char *letter, int times)
{
    size_t size;
    void *file = program_file(name, &size);
    const char *args[] = { name, letter, NULL };
    uint64_t start = time_now_us();

    for (int i = 0; i < times; i++) {
        Started s = { 0 };

        CHECK(process_start_file(name, file, size, &(ProcessArguments){ .args = args }, on_end, &s, &s.number) ==
              CODE_OK);
        wait_end(&s);
        CHECK(s.end.reason == PROCESS_FINISHED);
    }

    unsigned each = (unsigned)((time_now_us() - start) / times);

    mem_free(file);
    wait_programs(0);
    return each;
}

#endif

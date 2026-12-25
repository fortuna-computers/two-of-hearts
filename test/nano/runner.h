#ifndef RUNNER_H
#define RUNNER_H

typedef struct {
    const char *name;
    void (*run)(void);
} Test;

/* Made by CMake from tests.txt. The last one has no name. */
extern const Test tests[];

/* What follows the ":" in the test's name in tests.txt, or "". */
extern const char *test_argument;

#endif

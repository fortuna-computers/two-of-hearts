/* The kernel's own tests, as the test build knows them. */
#ifndef TESTS_H
#define TESTS_H

typedef struct {
    const char *name;
    void (*run)(void); /* the kernel_main of its file, renamed */
} Test;

/* Made by test/make-table.py from test/tests.txt. The last one has no name. */
extern const Test tests[];

/* What the PC gave the running test, such as the "write" of crash:write, or "". */
extern const char *test_argument;

/* fails.c: for the tests of the test build itself, so it isn't in the list. */
void test_build_fails(void);

#endif

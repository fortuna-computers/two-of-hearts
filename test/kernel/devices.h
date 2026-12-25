/* Shared by the tests of the device types' headers. Each fake function notes its name and its
 * arguments as text, and the test compares it: what is checked is that the shapes fit. */
#ifndef TEST_DEVICES_H
#define TEST_DEVICES_H

#include "driver.h"
#include "test.h"

static char noted[256];

#define NOTE(...) snprintf(noted, sizeof noted, __VA_ARGS__)

static inline void check_noted(int line, const char *expected)
{
    if (strcmp(noted, expected) != 0) {
        char text[600];
        snprintf(text, sizeof text, "expected: %s\nfound:    %s\n", expected, noted);
        test_print(text);
        test_check(false, __FILE__, line, "noted");
    }
    noted[0] = '\0';
}

/* Does something and checks what was noted; "" is nothing. */
#define NOTES(action, expected)          \
    do {                                 \
        action;                          \
        check_noted(__LINE__, expected); \
    } while (0)

/* The same for a call, which must also give this error. */
#define CALLS(call, error, expected)     \
    do {                                 \
        CHECK((call) == (error));        \
        check_noted(__LINE__, expected); \
    } while (0)

#endif

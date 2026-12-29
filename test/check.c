/* What CHECK and test_end do: here and not in test.h, so that the test build has it only once. */
#include "test.h"

atomic_int test_failures;

void test_check(bool ok, const char *file, int line, const char *condition)
{
    char text[256];

    if (ok)
        return;
    atomic_fetch_add(&test_failures, 1);
    snprintf(text, sizeof text, "%s:%d: failed: %s\n", file, line, condition);
    test_print(text);
}

_Noreturn void test_end(void)
{
    bool ok = atomic_load(&test_failures) == 0;

    test_print(ok ? "RESULT: ok\n" : "RESULT: failed\n");
    test_exit(ok);
}

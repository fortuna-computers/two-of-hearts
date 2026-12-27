/* A test that goes wrong as its argument says. It isn't in test/tests.txt: only
 * test/pc/pc-link.py asks for it, to see that each case is noticed. */
#include "build/tests.h"
#include "kernel.h"
#include "test.h"

void kernel_main(void)
{
    if (strcmp(test_argument, "check") == 0) {
        CHECK(1 + 1 == 3);
    } else if (strcmp(test_argument, "crash") == 0) {
        kernel_crash("the test asked for it");
    } else if (strcmp(test_argument, "never") == 0) {
        test_print("waiting for ever\n");
        for (;;)
            thread_sleep(FOREVER);
    } else if (strcmp(test_argument, "return") == 0) {
        return; /* without test_end */
    }
    test_end();
}

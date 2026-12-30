/* Linked into each of the kernel's tests: how the kernel starts it, and what test.h needs from the kernel.
 * The kernel_main of the test has another name here: test_main (the Makefile). */
#include "build/tests.h"
#include "log.h"
#include "pc-link/loaded-test.h"
#include "test.h"

const char *test_argument = "";

void test_main(void);

void test_print(const char *text)
{
    log_write_text(text, strlen(text));
}

_Noreturn void test_exit(bool ok)
{
    loaded_test_end(ok);
}

/* The only name that the kernel looks for. */
void test_entry(const char *argument)
{
    test_argument = argument;
    test_main();
    test_print("the test returned without test_end\n");
    test_exit(false);
}

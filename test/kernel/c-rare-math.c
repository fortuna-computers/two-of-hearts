/* The library rare-math.1: long double and complex numbers. */
#include "c-library-tests.h"

#include "fs.h"

void kernel_main(void)
{
    program_tests_init("c-rare-math");
    fs_start();
    check_works("", NULL, NULL);

    size_t before = settled_memory(); /* now that all files have been there once */

    check_works("T", NULL, NULL); /* the times are in the log */
    check_memory(before);
    test_end();
}

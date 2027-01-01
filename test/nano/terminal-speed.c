/* The memory and the time of the terminal's core on the board, in the log: test/programs/terminal-speed.c. */
#include "../kernel/program-tests.h"

void kernel_main(void)
{
    program_tests_init("terminal-speed");
    check_works("", NULL, NULL);
    test_end();
}

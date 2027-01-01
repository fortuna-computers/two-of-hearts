/* What reading 10 s of each format of soundfiles.1 takes on the board, in the log: test/programs/soundfiles-speed.c,
 * which fails over half of a core. */
#include "../kernel/program-tests.h"

void kernel_main(void)
{
    program_tests_init("soundfiles-speed");

    ProcessEnd end = run_program("s", NULL, NULL);

    check_worked("s", &end);
    test_end();
}

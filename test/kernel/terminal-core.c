/* The terminal's core, library/terminal/, in a program: test/programs/terminal-core.c. Most of its tests are in
 * test/pc/terminal.c. */
#include "program-tests.h"

void kernel_main(void)
{
    program_tests_init("terminal-core");
    for (const char *letter = "t\0k\0h\0r\0m\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    test_end();
}

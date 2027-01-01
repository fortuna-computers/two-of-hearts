/* base2h, messages, shared memory, names and ptys, by programs that use the library:
 * test/programs/library-communication.c, with library-partner.c. */
#include "program-tests.h"

void kernel_main(void)
{
    size_t partner_size;

    program_tests_init("library-communication");
    void *partner = program_file("library-partner", &partner_size);
    put("/tmp/library-partner.prog", partner, partner_size);
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        for (const char *letter = "g\0m\0n\0p\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        if (i > 0)
            check_memory(before);
    }
    test_end();
}

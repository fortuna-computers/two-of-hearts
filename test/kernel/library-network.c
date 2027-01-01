/* base2h, the network, by a program that uses the library, test/programs/library-network.c: over 127.0.0.1, with the
 * platform's own network. What a real one doesn't do on demand is in library-network-fake.c,
 * and whether memory is lost: the Nano's TCP keeps that of closed connections for a while. */
#include "network-common.h"
#include "program-tests.h"

#include "build/tests.h"

void kernel_main(void)
{
    program_tests_init("library-network");
    put("/tmp/library-network.prog", program, program_size); /* one of them starts another */
    drivers_start(network_only());
    for (const char *letter = "e\0c\0m\0b\0s\0t\0i\0u\0U\0w\0g\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    drivers_stop();
    test_end();
}

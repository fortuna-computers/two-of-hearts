/* Sockets in posix.1, by a program that compares them with Linux (test/programs/posix-compare.h): over 127.0.0.1, with
 * the platform's own network. Memory isn't compared: the Nano's TCP keeps that of closed connections for a while. */
#include "c-library-tests.h"
#include "network-common.h"

#include "build/tests.h"

void kernel_main(void)
{
    program_tests_init("posix-sockets");
    use_from_tmp("posix-sockets");
    drivers_start(network_only());
    check_works(NULL, NULL, NULL); /* what is compared */
    check_works("o", NULL, NULL);
    check_works("M", NULL, NULL); /* how fast, in the log */
    drivers_stop();
    test_end();
}

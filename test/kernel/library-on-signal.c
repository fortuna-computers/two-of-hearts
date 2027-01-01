/* base2h, the function of b2h_signal_on, by programs that use the library: test/programs/library-on-signal.c, with the
 * children of library-child.c. */
#include "program-tests.h"

#ifdef ESP_PLATFORM
#define LEAVES "20"
#define TIMES  "10"
#else
#define LEAVES "200"
#define TIMES  "500"
#endif

/* Whether this kernel can interrupt a program. */
#if defined ESP_PLATFORM && !PROTECT_PROGRAMS
#define SUPPORTED false
#else
#define SUPPORTED true
#endif

void kernel_main(void)
{
    size_t child_size;

    program_tests_init("library-on-signal");
    if (!SUPPORTED) {
        check_works("n", "1", NULL);
        test_end();
    }

    void *child = program_file("library-child", &child_size);
    put("/tmp/library-child.prog", child, child_size);
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        for (const char *letter = "c\0b\0w\0i\0r\0f\0"; *letter; letter += 2)
            check_works(letter, "1", NULL);
        check_works("l", LEAVES, NULL);
        check_works("t", LEAVES, NULL);
        if (i > 0)
            check_memory(before);
    }

    uint64_t start = time_now_us();
    check_works("m", TIMES, NULL);
    log_info("test", "signals and locks, " TIMES " times: %u ms", (unsigned)((time_now_us() - start) / 1000));
    test_end();
}

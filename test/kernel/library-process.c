/* base2h, starting programs and signals, by programs that use the library: test/programs/library-process.c, with the
 * children of library-child.c. */
#include "program-tests.h"

#ifdef ESP_PLATFORM
#define TIMES "5"
#else
#define TIMES "200"
#endif

void kernel_main(void)
{
    size_t child_size;

    program_tests_init("library-process");
    void *child = program_file("library-child", &child_size);
    put("/tmp/library-child.prog", child, child_size);
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        for (const char *letter = "e\0m\0a\0p\0i\0s\0u\0r\0d\0A\0"; *letter; letter += 2)
            check_works(letter, "1", NULL);
        if (i > 0)
            check_memory(before);
    }

    uint64_t start = time_now_us();
    check_works("t", TIMES, NULL);
    log_info("test", "4 threads that wait, " TIMES " times: %u ms", (unsigned)((time_now_us() - start) / 1000));
    test_end();
}

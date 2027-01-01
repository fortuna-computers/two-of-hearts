/* printf, scanf and decimals, of core.1, and assert, of res2h.1. Apart from c-library.c, which takes all the time that a
 * test has on the board. */
#include "c-library-tests.h"

#include "fs.h"

/* printf, scanf, decimals and assert. */
static void test_formats(void)
{
    use_from_tmp("c-assert"); /* it names core.1, and needs nothing of it */
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        use_program("c-printf");
        for (const char *letter = "t\0o\0l\0f\0e\0n\0s\0r\0w\0h\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        use_program("c-assert");
        check_works("m", NULL, NULL);
        check_stopped("a", " in abort, "); /* without an `error` */
        check_stopped("b", " in abort, ");
        if (i > 0)
            check_memory(before);
    }
    test_program("c-decimals");
    use_program("c-printf");
    for (const char *letter = "i\0d\0"; *letter; letter += 2) {
        ProcessEnd end = run_program(letter, NULL, NULL);

        CHECK(end.reason == PROCESS_FINISHED && end.result > 0 && end.result < 8192);
        log_info("test", "the stack of printf of %s: %d bytes", *letter == 'd' ? "a decimal" : "a whole number",
                 end.result);
    }
}

static void measure_formats(void)
{
    unsigned nothing = time_program("c-printf", "N", 5);

    log_info("test", "10,000 times printf(\"%%d\\n\") to /dev/null: %d us",
             (int)(time_program("c-printf", "I", 3) - nothing));
    log_info("test", "10,000 times printf(\"%%.3f\\n\") to /dev/null: %d us",
             (int)(time_program("c-printf", "D", 3) - nothing));
}

void kernel_main(void)
{
    program_tests_init("c-printf");
    fs_start();
    test_formats();
    measure_formats();
    test_end();
}

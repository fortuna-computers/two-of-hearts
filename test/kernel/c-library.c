/* Programs with the C library, res2h.1, which the kernel finds in /rom/lib. Without it: test/pc/c-library.sh. */
#include "program-tests.h"

static void check_ends(const char *letter, int result)
{
    ProcessEnd end = run_program(letter, NULL, NULL);

    CHECK(end.reason == PROCESS_FINISHED && end.result == result);
    if (end.result != result)
        log_error("test", "%s %s: %d, and not %d", program_name, letter, end.result, result);
}

static void test_ends(void)
{
    check_ends("r", 7); /* the result of main */
    check_ends("e", 6); /* exit, from inside */
    check_ends("o", 7); /* atexit, in the opposite order */
    check_ends("m", 7); /* 32 of them, and not one more */
    check_ends("a", 7); /* one that registers another */
    check_ends("_", 5);
    check_ends("q", 8); /* quick_exit */
}

static void test_start(void)
{
    const char *args[] = { program_name, "v", NULL }, *env[] = { "ONE=1", "TWO=", NULL };
    Started s = { 0 };

    CHECK(process_start_file(program_name, program, program_size, &(ProcessArguments){ .args = args, .env = env },
                             on_end, &s, &s.number) == CODE_OK);
    wait_end(&s);
    check_worked("v", &s.end);
    wait_programs(0);
}

/* Each has its own copy of the library's variables. */
static void test_two(void)
{
    Started a, b;

    start_waiting(&a, "s", "a,a,a,a,a,a,a,a,a,a", NULL);
    start_waiting(&b, "s", "b,b,b,b,b", NULL);
    wait_end(&a);
    wait_end(&b);
    CHECK(a.end.reason == PROCESS_FINISHED && a.end.result == 10);
    CHECK(b.end.reason == PROCESS_FINISHED && b.end.result == 5);
    wait_programs(0);
}

/* On the board the log has only the position, and the PC adds the function's name: test/user/c-library.py. */
static void test_crash(void)
{
    ProcessEnd end = run_program("c", NULL, NULL);

    check_crashed(&end, " of res2h.1");
#ifndef ESP_PLATFORM
    check_crashed(&end, " in strlen, ");
#endif
}

/* From the start of a program with the library to its end, and of one without it. */
static void measure(const char *name, const char *letter)
{
    size_t size;
    void *file = program_file(name, &size);
    const char *args[] = { name, letter, NULL };
    uint64_t start = time_now_us();

    for (int i = 0; i < 20; i++) {
        Started s = { 0 };

        CHECK(process_start_file(name, file, size, &(ProcessArguments){ .args = args }, on_end, &s, &s.number) ==
              CODE_OK);
        wait_end(&s);
    }
    log_info("test", "%s: %u us to start and end", name, (unsigned)((time_now_us() - start) / 20));
    mem_free(file);
    wait_programs(0);
}

void kernel_main(void)
{
    program_tests_init("c-ends");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        test_ends();
        test_start();
        test_two();
        test_crash();
        if (i > 0)
            check_memory(before);
    }
    measure("c-ends", "r");
    measure("answer", NULL);

    mem_free(program);
    program_name = "c-strings";
    program = program_file(program_name, &program_size);
    check_works("", "", "");
    test_end();
}

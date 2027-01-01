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
    check_ends("m", 7); /* 40 of them, which need malloc */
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

/* From the start of a program to its end, the average of these times. */
static unsigned time_program(const char *name, const char *letter, int times)
{
    size_t size;
    void *file = program_file(name, &size);
    const char *args[] = { name, letter, NULL };
    uint64_t start = time_now_us();

    for (int i = 0; i < times; i++) {
        Started s = { 0 };

        CHECK(process_start_file(name, file, size, &(ProcessArguments){ .args = args }, on_end, &s, &s.number) ==
              CODE_OK);
        wait_end(&s);
        CHECK(s.end.reason == PROCESS_FINISHED);
    }

    unsigned each = (unsigned)((time_now_us() - start) / times);

    mem_free(file);
    wait_programs(0);
    return each;
}

static void use_program(const char *name)
{
    mem_free(program);
    program_name = name;
    program = program_file(name, &program_size);
}

static void test_program(const char *name)
{
    use_program(name);
    check_works("", "", "");
}

/* ---- malloc, errno and what needs them ---- */

/* free stops the program at a mistake. The log has only the innermost function, which is inside free. */
static void check_stopped(const char *letter, const char *function)
{
    ProcessEnd end = run_program(letter, NULL, NULL);

    check_crashed(&end, " of res2h.1");
#ifndef ESP_PLATFORM
    check_crashed(&end, function);
#else
    (void)function;
#endif
}

static void test_memory(void)
{
    use_program("c-memory");
    for (const char *letter = "r\0z\0a\0c\0l\0n\0t\0e\0o\0s\0h\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    check_stopped("2", " in get_meta, "); /* freed twice */
    check_stopped("m", " in a_crash, "); /* freed in the middle */
    check_stopped("p", " in a_crash, "); /* written past the end */
}

static void measure_memory(void)
{
    static const struct {
        const char *letter, *what;
    } each[] = {
        { "A", "20,000 times malloc and free of 16 bytes" },
        { "B", "20,000 times malloc and free of 1 KB" },
        { "C", "200 times malloc and free of 100 KB" },
        { "E", "20,000 times errno" },
    };
    unsigned nothing = time_program("c-memory", "N", 3);

    for (size_t i = 0; i < sizeof each / sizeof each[0]; i++)
        log_info("test", "%s: %d us", each[i].what, (int)(time_program("c-memory", each[i].letter, 3) - nothing));
    ProcessEnd end = run_program("M", NULL, NULL);
    CHECK(end.reason == PROCESS_FINISHED && end.result > 1024);
    log_info("test", "the most that malloc gives, in blocks of 64 KB: %d KB", end.result);
}

static void measure(void)
{
    log_info("test", "c-ends: %u us to start and end", time_program("c-ends", "r", 20));
    log_info("test", "answer: %u us to start and end, without a library", time_program("answer", NULL, 20));
    /* Less the time of the same program without what is measured. */
    log_info("test", "100,000 divisions of double: %d us",
             (int)(time_program("c-arithmetic", "d", 3) - time_program("c-arithmetic", "n", 3)));
    log_info("test", "20 times qsort of 1,000 numbers: %d us",
             (int)(time_program("c-calculations", "q", 3) - time_program("c-calculations", "n", 3)));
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
    test_program("c-strings");
    test_program("c-calculations");
    test_program("c-arithmetic");
    measure();
    test_memory();
    measure_memory();
    test_end();
}

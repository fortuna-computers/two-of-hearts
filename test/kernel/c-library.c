/* Programs with the C library, res2h.1, which the kernel finds in /rom/lib. Without it: test/pc/c-library.sh.
 * printf, scanf, decimals and assert: c-formats.c. */
#include "c-library-tests.h"
#include "copy-places.h"

#include "fs.h"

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

/* ---- Which libraries are loaded ---- */

static bool has_library(const Started *s, const char *name)
{
    char path[32], key[24], text[NAME_SIZE];
    bool found = false;

    snprintf(path, sizeof path, "/proc/%d/info", s->number);

    Database *info = open_db(path, OPEN_READ);

    for (int i = 0; snprintf(key, sizeof key, "libraries/%d", i),
         db_get_text(info, key, text, sizeof text, NULL) == OK; i++)
        found |= strstr(text, name) != NULL;
    CHECK(db_close(info) == OK);
    return found;
}

/* A program that is linked with core.1 and uses nothing of it doesn't get it. */
static void test_not_loaded(void)
{
    Started s;

    use_program("c-ends");
    start_waiting(&s, "s", "a,a,a,a,a,a,a,a,a,a", NULL);
    CHECK(has_library(&s, "res2h.1") && !has_library(&s, "core.1") && !has_library(&s, "base2h.1"));
    wait_end(&s);
    wait_programs(0);
    use_program("c-assert"); /* assert is in res2h.1 */
    start_waiting(&s, "W", NULL, NULL);
    CHECK(has_library(&s, "res2h.1") && !has_library(&s, "core.1"));
    wait_end(&s);
    wait_programs(0);
    use_program("c-files");
    start_waiting(&s, "W", NULL, NULL);
    CHECK(has_library(&s, "res2h.1") && has_library(&s, "core.1") && has_library(&s, "base2h.1"));
    wait_end(&s);
    wait_programs(0);
}

/* ---- Files: core.1 ---- */

static void set_keep_free(size_t bytes)
{
    ValueData data = { .type = VALUE_UNSIGNED, .unsigned_number = bytes };
    PartValue value;

    CHECK(part_value_find(part_find("ramdisk"), "keep_free", &value));
    CHECK(part_value_change(&value, &data) == OK);
}

/* A program that writes in a file when /tmp takes no more. */
static void test_full(void)
{
    PartValue value;
    ValueData before;

    CHECK(part_value_find(part_find("ramdisk"), "keep_free", &value) && part_value_read(&value, &before) == OK);
    put_text("/tmp/full", "small");
    set_keep_free(mem_free_size());
    check_works("f", NULL, NULL);
    set_keep_free((size_t)before.unsigned_number);
    remove_name("/tmp", "full");
}

static void test_files(void)
{
    use_from_tmp("c-descriptors");
    for (const char *letter = "e\0n\0f\0s\0g\0c\0p\0r\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);

    use_from_tmp("c-files");
    for (int i = 0; i < 2; i++) { /* the second time, all files have been there once */
        size_t before = settled_memory();

        for (const char *letter = "m\0s\0l\0b\0a\0p\0r\0n\0d\0t\0o\0w\0e\0i\0h\0x\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        test_full();
        if (i > 0)
            check_memory(before);
    }
}

static void measure_files(void)
{
    check_works("M", NULL, NULL);
    unsigned nothing = time_program("c-files", "N", 10);

    log_info("test", "c-files: %u us to start and end, with core.1 and base2h.1", nothing);
    log_info("test", "100,000 times putchar to /dev/null: %d us", (int)(time_program("c-files", "P", 3) - nothing));
    log_info("test", "1 MB of /tmp with fread, in pieces of 4 KB: %d us",
             (int)(time_program("c-files", "R", 3) - nothing));
    remove_name("/tmp", "large");
}

/* ---- malloc, errno and what needs them ---- */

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
    make_card(&cards[0], 2000, 4);
    program_tests_init("c-ends");
    drivers_start(drivers);
    fs_start();
    put_in(&cards[0]);
    wait_for("/sd");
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
    test_not_loaded();
    test_files();
    measure_files();
    drivers_stop();
    test_end();
}

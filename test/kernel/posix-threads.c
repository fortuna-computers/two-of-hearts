/* The trial of POSIX's threads (8.7): a library in the program makes them, with the calls that there are. All is checked
 * by posix-threads.c of test/programs/, with its library in posix-threads.h; posix-threads-fast.c is the same with -O2. */
#include "program-tests.h"

#include "stream.h"

/* How many times. On the board fewer: there a turn between two threads takes 0.4 ms. */
#ifdef ESP_PLATFORM
#define ADDED "1000" /* by each of 4 threads */
#define THINGS "800"
#define RACES "300"
#define AT_ONCE "6" /* at least, beside the main one: they share the 8 areas of memory protection */
#define TIMED "300"
#define AGAIN "100" /* threads in a row, with -O2 */
#else
#define ADDED "100000"
#define THINGS "10000"
#define RACES "2000"
#define AT_ONCE "63"
#define TIMED "5000"
#define AGAIN IN_A_ROW
#endif
#define IN_A_ROW "1000"

static const char *const programs[] = { "posix-threads", "posix-threads-fast" };

static void put_other(void)
{
    size_t size;
    void *file = program_file("posix-threads-other", &size);
    Stream *stream;

    CHECK(stream_open("/tmp/posix-threads-other.prog", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    CHECK(stream_write(stream, file, size, NULL, 0) == OK && stream_close(stream) == OK);
    mem_free(file);
}

static void test_cases(const char *in_a_row)
{
    const char *const cases[][2] = {
        { "a", ADDED }, { "k", "" }, { "q", THINGS }, { "b", "" }, { "l", RACES }, { "e", "" },
        { "o", in_a_row }, { "n", AT_ONCE }, { "v", "" }, { "s", RACES }, { "h", "" }, { "p", "" }, { "c", "" },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        uint64_t start = time_now_us();

        check_works(cases[i][0], cases[i][1], "");
        log_info("test", "%s %s: %d ms", program_name, cases[i][0], (int)((time_now_us() - start) / 1000));
    }
}

static void test_main_leaves(void)
{
    int before = logged_times("main has gone, and this goes on");

    check_works("x", "", "");
    CHECK(logged_times("main has gone, and this goes on") == before + 1);
}

static void test_stopped(void)
{
    Started s;

    start_waiting(&s, "w", "", "");
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    wait_programs(0);
}

void kernel_main(void)
{
    program_tests_init(programs[0]);
    put_other();
    create_shared("count", "block", "size", NULL, sizeof(int));
    check_works("r", "", ""); /* without the library, so once is enough */

    for (size_t i = 0; i < 2; i++) {
        program_name = programs[i];
        mem_free(program);
        program = program_file(program_name, &program_size);
        size_t before = settled_memory();
        test_cases(i == 0 ? IN_A_ROW : AGAIN);
        test_main_leaves();
        test_stopped();
        check_works("T", TIMED, "");
        check_memory(before);
    }
    test_end();
}

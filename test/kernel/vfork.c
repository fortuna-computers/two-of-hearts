/* The trial of vfork (8.1): a library in the program does it, with process_start. All is checked by vfork.c of
 * test/programs/, with its library in vfork.h; vfork-fast.c is the same with -O2. */
#include "program-tests.h"

#include "stream.h"

/* On the board too: the whole test takes 7 s there. */
#define IN_A_ROW "1000"
#define TIMED 100

static const char *const programs[] = { "vfork", "vfork-fast" };

static void put_program(const char *name)
{
    char path[40];
    size_t size;
    void *file = program_file(name, &size);
    Stream *stream;

    snprintf(path, sizeof path, "/tmp/%s.prog", name);
    CHECK(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0) == OK);
    CHECK(stream_write(stream, file, size, NULL, 0) == OK && stream_close(stream) == OK);
    mem_free(file);
}

static void test_cases(void)
{
    static const char *const letters[] = { "r", "n", "c", "s", "f", "e", "v", "k", "b", "t" };
    char path[40];

    for (size_t i = 0; i < sizeof letters / sizeof letters[0]; i++)
        check_works(letters[i], "", "");
    snprintf(path, sizeof path, "/tmp/%s.prog", program_name);
    check_works("i", path, "");
}

static void test_stopped_in_child(void)
{
    Started s;

    start_waiting(&s, "z", "", "");
    CHECK(process_end(s.number) == OK);
    wait_end(&s);
    CHECK(s.end.reason == PROCESS_STOPPED);
    wait_programs(0);
}

/* Each start with its end, in microseconds. */
static int time_of(const char *letter)
{
    char times[8];

    snprintf(times, sizeof times, "%d", TIMED);
    uint64_t start = time_now_us();
    check_works(letter, times, "");
    return (int)((time_now_us() - start) / TIMED);
}

void kernel_main(void)
{
    program_tests_init(programs[0]);
    for (size_t i = 0; i < 2; i++)
        put_program(programs[i]);
    put_program("vfork-child");

    for (size_t i = 0; i < 2; i++) {
        program_name = programs[i];
        mem_free(program);
        program = program_file(program_name, &program_size);
        test_cases();
        size_t before = settled_memory();
        test_stopped_in_child();
        check_works("m", IN_A_ROW, "");
        check_memory(before);
        int with_vfork = time_of("V"), plain = time_of("P");
        log_info("test", "%s: a child takes %d us with vfork, %d with process_start", program_name,
                 with_vfork, plain);
    }
    test_end();
}

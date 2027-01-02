/* Signals in posix.1, by a program that compares them with Linux (test/programs/posix-compare.h). */
#include "c-library-tests.h"

/* To the program's `signals`, from the kernel, as Ctrl-C is. */
static void send_stop(const Started *s)
{
    char path[40];
    Stream *signals;

    snprintf(path, sizeof path, "/proc/%d/signals", s->number);
    CHECK(stream_open(path, OPEN_WRITE, &signals, 0) == OK);
    CHECK(stream_write(signals, "stop", 4, NULL, 0) == OK && stream_close(signals) == OK);
}

static void check_stop(const char *letter, ProcessEndReason reason)
{
    Started s;

    start_waiting(&s, letter, NULL, NULL);
    send_stop(&s);
    wait_end(&s);
    CHECK(s.end.reason == reason && s.end.result == 0);
    if (s.end.reason == PROCESS_FINISHED)
        check_worked(letter, &s.end);
    wait_programs(0);
}

static void test_each(void)
{
    for (const char *letter = "b\0q\0m\0w\0t\0"; *letter; letter += 2) {
        log_info("test", "%s", letter);
        check_works(letter, NULL, NULL);
        wait_programs(0);
    }
}

void kernel_main(void)
{
    program_tests_init("posix-signals");
    processes_start_thread(); /* a program that pauses itself needs it */
    use_from_tmp("posix-signals");
    check_works(NULL, NULL, NULL); /* what is compared */
    wait_programs(0);
    test_each();
#ifndef ESP_PLATFORM /* again, for the memory: on the board it would pass the limit of 30 s */
    size_t before = settled_memory();

    test_each();
    check_works(NULL, NULL, NULL);
    check_memory(before);
#endif
    check_stop("i", PROCESS_FINISHED);
    check_stop("d", PROCESS_STOPPED);
    check_stop("n", PROCESS_STOPPED);
    check_works("T", NULL, NULL); /* what it costs, in the log */
    CHECK(update("/tmp", (DbChange[]){ { .action = DB_REMOVE, .key = "posix-signals.prog" }, { 0 } }) == OK);
    test_end();
}

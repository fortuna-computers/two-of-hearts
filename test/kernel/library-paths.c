/* What res2h does by path, and creating, by a program that uses the library: test/programs/library-paths.c. */
#include "program-tests.h"

static void number_of(const Started *s, char text[12])
{
    snprintf(text, 12, "%d", s->number);
}

/* Runs one that ends another: run_program counts on the others staying. */
static void run_against(const char *letter, const Started *other)
{
    Started s;
    char number[12];

    number_of(other, number);
    start_program(&s, letter, number, NULL);
    wait_end(&s);
    check_worked(letter, &s.end);
}

static void test_cancel(void)
{
    Started copier;

    start_waiting(&copier, "C", NULL, NULL);
    run_against("x", &copier);
    wait_end(&copier);
    check_worked("C", &copier.end);
    wait_programs(0);
}

/* Removing a program's folder ends it. */
static void test_remove_program(void)
{
    Started other;

    start_waiting(&other, "w", NULL, NULL);
    run_against("k", &other);
    wait_end(&other);
    CHECK(other.end.reason == PROCESS_STOPPED);
    wait_programs(0);
}

void kernel_main(void)
{
    program_tests_init("library-paths");
    put("/tmp/library-paths.prog", program, program_size);
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        for (const char *letter = "n\0m\0l\0c\0"; *letter; letter += 2)
            check_works(letter, NULL, NULL);
        test_cancel();
        test_remove_program();
        if (i > 0)
            check_memory(before);
    }
    test_end();
}

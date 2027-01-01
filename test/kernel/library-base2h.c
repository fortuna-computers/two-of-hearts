/* base2h, by programs that use the library: test/programs/library-program.c and library-folders.c. What it exports:
 * test/pc/library-names.sh. */
#include "program-tests.h"

static void *folders_program;
static size_t folders_size;

static void run(const void *file, size_t size, const char *letter, const char *more, const char **env,
                const char *folder)
{
    Started s = { 0 };
    const char *args[] = { "library-base2h", letter, more, NULL };
    size_t others = processes_list(NULL, 0);

    CHECK(process_start_file("library-base2h", file, size,
                             &(ProcessArguments){ .args = args, .env = env, .folder = folder }, on_end, &s,
                             &s.number) == CODE_OK);
    wait_end(&s);
    wait_programs(others);
    check_worked(letter, &s.end);
}

static void run_program_itself(const char *letter, const char **env, const char *folder)
{
    run(program, program_size, letter, NULL, env, folder);
}

static void run_folders(const char *letter, const char *more)
{
    run(folders_program, folders_size, letter, more, NULL, NULL);
}

void kernel_main(void)
{
    const char *env[] = { "A=1", "B=two", "EMPTY=", NULL };

    program_tests_init("library-program");
    folders_program = program_file("library-folders", &folders_size);
    put("/tmp/library-program.prog", program, program_size);
    for (int i = 0; i < 2; i++) { /* the second time, all has been there once */
        size_t before = settled_memory();

        run_program_itself("v", env, "/tmp");
        run_program_itself("n", NULL, NULL);
        run_program_itself("i", NULL, NULL);
        run_program_itself("g", NULL, NULL);
        run_program_itself("f", env, "/tmp/");
        for (const char *letter = "e\0n\0t\0l\0"; *letter; letter += 2)
            run_folders(letter, NULL);
        if (i > 0)
            check_memory(before);
    }

    run_folders("h", "m");
    uint64_t start = time_now_us();
    run_folders("h", "n"); /* nothing: what starting and ending take */
    uint64_t nothing = time_now_us() - start;
    start = time_now_us();
    run_folders("h", "l");
    log_info("test", "100 files listed in %u us", (unsigned)((time_now_us() - start - nothing) / 10));
    run_folders("h", "r");
    test_end();
}

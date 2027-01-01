/* base2h, by programs that use the library: test/programs/library-program.c, library-folders.c, library-input.c,
 * library-small.c and library-whole.c. What it exports: test/pc/library-names.sh. */
#include "program-tests.h"

#include "input/key.h"
#include "input/layout.h"

static void *folders_program, *input_program, *small_program, *whole_program;
static size_t folders_size, input_size, small_size, whole_size;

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

/* All the names of the keys that the kernel gives, with a space after each. */
static const char *kernel_key_names(void)
{
    static char names[512];
    size_t size = 0;

    for (int locks = 0; locks <= LAYOUT_LOCK_NUM; locks += LAYOUT_LOCK_NUM)
        for (int key = 0; key < 256; key++) {
            char name[KEY_NAME_SIZE], with_space[KEY_NAME_SIZE + 1];

            if (!key_name(layout_find("us"), (uint16_t)key, 0, (unsigned)locks, name) || !key_is_fixed_name(name))
                continue;
            snprintf(with_space, sizeof with_space, "%s ", name);
            if (strstr(names, with_space))
                continue;
            CHECK(size + strlen(with_space) < sizeof names);
            if (size + strlen(with_space) >= sizeof names)
                break;
            strcpy(names + size, with_space);
            size += strlen(with_space);
        }
    return names;
}

static void run_input(const char *letter, const char *more)
{
    run(input_program, input_size, letter, more, NULL, NULL);
}

static void run_program_itself(const char *letter, const char **env, const char *folder)
{
    run(program, program_size, letter, NULL, env, folder);
}

static void run_folders(const char *letter, const char *more)
{
    run(folders_program, folders_size, letter, more, NULL, NULL);
}

static void run_small(const char *letter, const char *more)
{
    run(small_program, small_size, letter, more, NULL, NULL);
}

static void check_small_log(void)
{
    CHECK(logged_times("library-base2h: small: one line\n") > 0);
    CHECK(logged_times("library-base2h: small: first of two\n") > 0);
    CHECK(logged_times("library-base2h: small: second of two\n") > 0);
    CHECK(logged_times("library-base2h: LLLL") > 0 && logged_times("END") == 0); /* the long one is cut */
}

void kernel_main(void)
{
    const char *env[] = { "A=1", "B=two", "EMPTY=", NULL };

    program_tests_init("library-program");
    folders_program = program_file("library-folders", &folders_size);
    input_program = program_file("library-input", &input_size);
    small_program = program_file("library-small", &small_size);
    whole_program = program_file("library-whole", &whole_size);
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
        run_input("k", kernel_key_names());
        for (const char *letter = "m\0b\0l\0"; *letter; letter += 2)
            run_input(letter, NULL);
        for (const char *letter = "c\0u\0r\0l\0"; *letter; letter += 2)
            run_small(letter, NULL);
        run(whole_program, whole_size, "", NULL, NULL, NULL); /* every function is there */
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

    check_small_log();
    start = time_now_us();
    run_small("h", "n");
    nothing = time_now_us() - start;
    start = time_now_us();
    run_small("h", "u");
    log_info("test", "the uptime read in %u ns", (unsigned)(time_now_us() - start - nothing));
    test_end();
}

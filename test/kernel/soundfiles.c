/* soundfiles.1, the library of sound files, by programs: test/programs/soundfiles-wav.c, soundfiles-midi.c,
 * soundfiles-mp3.c, soundfiles-mod.c, soundfiles-xm.c and soundfiles-any.c, which use it, and soundfiles-source.c,
 * soundfiles-mp3-source.c and soundfiles-xm-math.c, which test what it hides. What it exports: test/pc/library-names.sh. */
#include "program-tests.h"

/* The libraries of the program, which is running. */
static bool has_soundfiles(int number)
{
    char path[32], key[24], text[64];
    bool found = false;

    snprintf(path, sizeof path, "/proc/%d/info", number);

    Database *info = open_db(path, OPEN_READ);

    for (int i = 0;; i++) {
        snprintf(key, sizeof key, "libraries/%d", i);
        if (db_get_text(info, key, text, sizeof text, NULL) != OK)
            break;
        found = found || strcmp(text, "/rom/lib/soundfiles.1") == 0;
    }
    CHECK(db_close(info) == OK);
    return found;
}

static void check_libraries(bool wanted)
{
    Started s;

    start_waiting(&s, "w", NULL, NULL);
    CHECK(has_soundfiles(s.number) == wanted);
    wait_end(&s);
    check_worked("w", &s.end);
    wait_programs(0);
}

static void use(const char *name)
{
    program_name = name;
    program = program_file(name, &program_size);
}

void kernel_main(void)
{
    program_tests_init("soundfiles-wav");
    for (const char *letter = "p\0f\0c\0e\0s\0F\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    check_libraries(true);

    use("soundfiles-midi");
    for (const char *letter = "k\0t\0s\0x\0c\0j\0r\0F\0d\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);

    use("soundfiles-source");
    check_works("e", NULL, NULL);
    check_works("l", NULL, NULL);
    check_works("j", NULL, NULL);
    check_libraries(false);

    use("soundfiles-mp3");
    for (const char *letter = "i\0e\0v\0t\0p\0s\0E\0m\0d\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    use("soundfiles-mp3-source");
    check_works("e", NULL, NULL);

    use("soundfiles-mod");
    for (const char *letter = "t\0l\0e\0c\0b\0h\0s\0m\0d\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);

    use("soundfiles-xm");
    for (const char *letter = "t\0e\0c\0r\0h\0s\0x\0" "2\0m\0d\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    use("soundfiles-xm-math");
    check_works("a", NULL, NULL);

    use("soundfiles-any");
    for (const char *letter = "a\0f\0p\0e\0n\0"; *letter; letter += 2)
        check_works(letter, NULL, NULL);
    test_end();
}

/* base2h, settings, by a program that uses the library: test/kernel/library-settings.c starts it. The first argument
 * is a letter that says which. Returns 0, or the line of the first thing that wasn't as it should, which it also
 * logs. */
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define APP "lib-test"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static bool text_is(const char *name, const char *otherwise, size_t size, const char *expected)
{
    char to[64];

    memset(to, '#', sizeof to);
    b2h_settings_get_text(APP, name, otherwise, to, size);
    return strcmp(to, expected) == 0 && to[size] == '#';
}

/* Each getter gives its default. */
static bool all_default(const char *program, const char *name)
{
    char to[8];

    b2h_settings_get_text(program, name, "none", to, sizeof to);
    return b2h_settings_get_int(program, name, 7) == 7 && b2h_settings_get_bool(program, name, true) &&
           !b2h_settings_get_bool(program, name, false) && b2h_settings_get_decimal(program, name, 2.5) == 2.5 &&
           strcmp(to, "none") == 0;
}

static int no_card(void)
{
    NEED(all_default(APP, "number"));
    NEED(b2h_settings_set_int(APP, "number", 1) == ERROR_SETTINGS_NO_CARD);
    NEED(b2h_settings_set_bool(APP, "yes", true) == ERROR_SETTINGS_NO_CARD);
    NEED(b2h_settings_set_decimal(APP, "decimal", 1.5) == ERROR_SETTINGS_NO_CARD);
    NEED(b2h_settings_set_text(APP, "colors/text", "red") == ERROR_SETTINGS_NO_CARD);
    NEED(b2h_settings_reset(APP, "number") == OK); /* nothing to remove */
    NEED(all_default(APP, "number"));
    return 0;
}

static int bad_names(void)
{
    static const char *const programs[] = { "", "a/b", ".", "..", "../settings", NULL };

    for (size_t i = 0; i < sizeof programs / sizeof programs[0]; i++) {
        Database *db = (Database *)1;

        NEED(all_default(programs[i], "number"));
        NEED(b2h_settings_set_int(programs[i], "number", 1) == ERROR_FILE_BAD_NAME);
        NEED(b2h_settings_set_text(programs[i], "number", "x") == ERROR_FILE_BAD_NAME);
        NEED(b2h_settings_reset(programs[i], "number") == ERROR_FILE_BAD_NAME);
        NEED(b2h_settings_open(programs[i], &db) == ERROR_FILE_BAD_NAME && !db);
    }
    /* One that the kernel doesn't take: a line in the log. */
    NEED(b2h_settings_get_int("a b", "number", 7) == 7);
    NEED(b2h_settings_set_int("a b", "number", 1) == ERROR_FILE_BAD_NAME);
    return 0;
}

/* Each type, missing, there, and read as another. */
static int types(void)
{
    NEED(all_default(APP, "number") && all_default(APP, "colors/text"));

    NEED(b2h_settings_set_int(APP, "number", INT64_MIN + 1) == OK);
    NEED(b2h_settings_set_bool(APP, "yes", true) == OK);
    NEED(b2h_settings_set_decimal(APP, "decimal", -0.25) == OK);
    NEED(b2h_settings_set_text(APP, "colors/text", "white") == OK);
    NEED(b2h_settings_set_text(APP, "colors/deep/back", "blue") == OK);

    NEED(b2h_settings_get_int(APP, "number", 7) == INT64_MIN + 1);
    NEED(b2h_settings_get_bool(APP, "yes", false));
    NEED(b2h_settings_get_decimal(APP, "decimal", 2.5) == -0.25);
    NEED(text_is("colors/text", "none", 16, "white") && text_is("colors/deep/back", "none", 16, "blue"));

    /* Of another type, but for a whole number as a decimal. */
    NEED(b2h_settings_get_int(APP, "yes", 7) == 7 && b2h_settings_get_int(APP, "decimal", 7) == 7);
    NEED(b2h_settings_get_bool(APP, "number", true) && !b2h_settings_get_bool(APP, "number", false));
    NEED(b2h_settings_get_decimal(APP, "colors/text", 2.5) == 2.5 && text_is("number", "none", 16, "none"));
    NEED(b2h_settings_get_int(APP, "colors", 7) == 7);
    NEED(b2h_settings_set_int(APP, "whole", 3) == OK && b2h_settings_get_decimal(APP, "whole", 2.5) == 3.0);

    /* A key inside what isn't an object. */
    NEED(b2h_settings_set_int(APP, "number/a", 1) != OK);
    NEED(b2h_settings_get_int(APP, "number", 7) == INT64_MIN + 1);
    return 0;
}

static int texts(void)
{
    static const char word[] = "a\xc3\xa7\xc3\xa3o"; /* "ação": 6 bytes */
    char same[16] = "abcdefgh";

    NEED(b2h_settings_set_text(APP, "word", "1234567") == OK);
    NEED(text_is("word", "none", 8, "1234567"));  /* just fits */
    NEED(text_is("word", "none", 7, "none"));     /* one byte more */
    NEED(text_is("word", "longest", 7, "longes")); /* the default doesn't fit either */

    /* A default is cut between two characters. */
    NEED(text_is("missing", word, 7, word) && text_is("missing", word, 6, "a\xc3\xa7\xc3\xa3"));
    NEED(text_is("missing", word, 5, "a\xc3\xa7") && text_is("missing", word, 4, "a\xc3\xa7"));
    NEED(text_is("missing", word, 3, "a") && text_is("missing", word, 2, "a") && text_is("missing", word, 1, ""));
    b2h_settings_get_text(APP, "missing", "x", same, 0); /* nothing is written */
    NEED(strcmp(same, "abcdefgh") == 0);

    /* The default in the memory where it goes. */
    b2h_settings_get_text(APP, "missing", same, same, sizeof same);
    NEED(strcmp(same, "abcdefgh") == 0);

    NEED(b2h_settings_set_text(APP, "word", word) == OK && text_is("word", "", 16, word));
    return 0;
}

/* Saved by types() and texts(), in other programs. */
static int reset(void)
{
    NEED(b2h_settings_get_int(APP, "number", 7) == INT64_MIN + 1 && text_is("colors/text", "none", 16, "white"));
    NEED(b2h_settings_reset(APP, "number") == OK && b2h_settings_get_int(APP, "number", 7) == 7);
    NEED(b2h_settings_reset(APP, "number") == OK); /* no longer there */
    NEED(b2h_settings_reset(APP, "none/at/all") == OK);
    NEED(b2h_settings_reset(APP, "colors") == OK && text_is("colors/deep/back", "none", 16, "none"));
    NEED(b2h_settings_reset(APP, "yes") == OK && b2h_settings_reset(APP, "decimal") == OK);
    NEED(b2h_settings_reset(APP, "word") == OK && b2h_settings_reset(APP, "whole") == OK);
    return 0;
}

static int several(void)
{
    Database *db, *other;

    NEED(b2h_settings_open(APP, &db) == OK);
    NEED(res2h_db_set_int(db, "width", 80) == OK && res2h_db_set_int(db, "height", 25) == OK);
    NEED(b2h_settings_get_int(APP, "width", 7) == 7); /* not saved yet */
    NEED(res2h_db_close(db) == OK);
    NEED(b2h_settings_get_int(APP, "width", 7) == 80 && b2h_settings_get_int(APP, "height", 7) == 25);

    /* A change by another, while it is open. */
    NEED(b2h_settings_open(APP, &other) == OK);
    NEED(b2h_settings_set_int(APP, "width", 132) == OK && b2h_settings_reset(APP, "height") == OK);
    int64_t width;

    NEED(res2h_db_get_int(other, "width", &width) == OK && width == 132);
    NEED(res2h_db_close(other) == OK && b2h_settings_reset(APP, "width") == OK);
    return 0;
}

/* /rom/settings/test of the tests' image has volume = 70 and window/width = 640. */
static int defaults_of_rom(void)
{
    NEED(b2h_settings_get_int("test", "volume", 7) == 70 && b2h_settings_get_int("test", "window/width", 7) == 640);
    NEED(b2h_settings_set_int("test", "volume", 40) == OK && b2h_settings_get_int("test", "volume", 7) == 40);
    NEED(b2h_settings_reset("test", "volume") == OK && b2h_settings_get_int("test", "volume", 7) == 70);
    NEED(b2h_settings_reset("test", "volume") == OK);
    return 0;
}

/* The card's file has a mistake: only the defaults show, and it can't be saved to. */
static int mistake(void)
{
    NEED(all_default("broken", "number"));
    NEED(b2h_settings_set_int("broken", "number", 1) == ERROR_BAD_TEXT);
    NEED(b2h_settings_reset("broken", "number") == OK); /* nothing is seen there to remove */
    return 0;
}

/* For the times: 'r' reads 10 times, 'w' saves 10 times, and 'n' does nothing. */
static int timed(char what)
{
    if (what == 'r')
        for (int i = 0; i < 10; i++)
            NEED(b2h_settings_get_int(APP, "time", 7) == 100);
    if (what == 'w')
        for (int i = 0; i < 10; i++)
            NEED(b2h_settings_set_int(APP, "time", 109 - i) == OK);
    if (what == 'm')
        NEED(b2h_settings_set_int(APP, "time", 100) == OK);
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    switch (args[1][0]) {
    case 'c': return no_card();
    case 'b': return bad_names();
    case 't': return types();
    case 'x': return texts();
    case 'z': return reset();
    case 's': return several();
    case 'd': return defaults_of_rom();
    case 'e': return mistake();
    case 'h': return timed(args[2][0]);
    }
    return -1;
}

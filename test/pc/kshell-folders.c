/* Kshell's cd and ls, the prompt, and what Tab offers for paths, on /tmp. */
#include "clock.h"
#include "database.h"
#include "kernel.h"
#include "kshell/output.h"
#include "ramdisk.h"
#include "rom.h"
#include "stream.h"

static size_t free_before; /* with nothing open */

/* ---- Making things ---- */

static void put_file(const char *path, const char *contents)
{
    Stream *stream;
    size_t written;

    CHECK(stream_open(path, OPEN_WRITE | OPEN_NEW, &stream, FOREVER) == OK);
    if (*contents)
        CHECK(stream_write(stream, contents, strlen(contents), &written, FOREVER) == OK);
    CHECK(stream_close(stream) == OK);
}

/* The changes of one folder. */
static Database *db;

static void begin(const char *folder)
{
    CHECK(db_open(folder, OPEN_WRITE, &db, NULL, FOREVER) == OK);
}

static void end(void)
{
    CHECK(db_close(db) == OK);
}

static const char *key_of(const char *name, const char *field)
{
    static char key[NAME_SIZE + 20];

    snprintf(key, sizeof key, "%s/%s", name, field);
    return key;
}

#define DATE "2026-12-28T14:30:59Z"

/* to: of a link, or NULL for a folder. */
static void add(const char *name, const char *to)
{
    CHECK(db_set_empty(db, name, DB_OBJECT) == OK);
    CHECK(db_set_text(db, key_of(name, "type"), to ? "link" : "folder") == OK);
    if (to)
        CHECK(db_set_text(db, key_of(name, "to"), to) == OK);
    CHECK(db_set_text(db, key_of(name, "date"), DATE) == OK);
}

static void make_files(void)
{
    static char large[4182016 / 4 + 1];

    begin("/tmp");
    add("music", NULL);
    add("empty", NULL);
    add("best", "/tmp/music/best");
    add("songs", "music");
    add("lost", "/tmp/nowhere");
    add("circle", "circle");
    add("file link", "note");
    end();
    begin("/tmp/music");
    add("best", NULL);
    add("two words", NULL);
    end();
    memset(large, 'x', sizeof large - 1);
    put_file("/tmp/note", "123");
    put_file("/tmp/music/song.mp3", large);
    put_file("/tmp/music/a~b", "");
    put_file("/tmp/music/line\nend", "1");
    begin("/tmp/music");
    CHECK(db_set_text(db, "song.mp3/date", "2026-12-28T23:59:00Z") == OK);
    CHECK(db_set_bool(db, "song.mp3/read_only", true) == OK);
    CHECK(db_set_text(db, "a~0b/date", DATE) == OK);
    CHECK(db_set_bool(db, "a~0b/executable", true) == OK);
    CHECK(db_set_bool(db, "a~0b/read_only", true) == OK);
    CHECK(db_set_text(db, "line\nend/date", DATE) == OK);
    end();
    begin("/tmp");
    CHECK(db_set_text(db, "note/date", DATE) == OK);
    end();
}

/* ---- cd ---- */

/* The command says this, and then the prompt is as given. */
static void check_cd(int line, const char *command, const char *output, const char *prompt)
{
    run_and_compare(command, output, line);
    test_check(strcmp(path_prompt(200), prompt) == 0, __FILE__, line, path_prompt(200));
}
#define CD(command, output, prompt) check_cd(__LINE__, command, output, prompt)

static void test_cd(void)
{
    CD("cd", "", "kshell> ");
    CD("cd tmp", "", "kshell /tmp> ");
    CD("cd music", "", "kshell /tmp/music> ");
    CD("cd \"two words\"", "", "kshell /tmp/music/two words> ");
    CD("cd ..", "", "kshell /tmp/music> ");
    CD("cd song.mp3", "!/tmp/music/song.mp3: not a folder\n", "kshell /tmp/music> ");
    CD("cd none", "!/tmp/music/none: no such file or folder\n", "kshell /tmp/music> ");
    CD("cd song.mp3/x", "!/tmp/music/song.mp3/x: not a folder\n", "kshell /tmp/music> ");
    CD("cd /tmp/songs", "", "kshell /tmp/songs> "); /* a link */
    CD("cd best", "", "kshell /tmp/songs/best> ");
    CD("cd ../..", "", "kshell /tmp> "); /* back to where the link is */
    CD("cd lost", "!/tmp/lost: no such file or folder\n", "kshell /tmp> ");
    CD("cd a b", "!usage: cd [PATH]\n", "kshell /tmp> ");
    CD("cd /dev", "", "kshell /dev> ");
    CD("cd /", "", "kshell> ");

    /* It goes away. */
    begin("/tmp");
    add("gone", NULL);
    end();
    CD("cd /tmp/gone", "", "kshell /tmp/gone> ");
    begin("/tmp");
    CHECK(db_remove(db, "gone") == OK);
    end();
    CD("ls", "!/tmp/gone: no such file or folder\n", "kshell /tmp/gone> ");
    CD("cd ..", "", "kshell /tmp> ");
    CD("cd", "", "kshell> ");
}

/* ---- ls ---- */

#define FOLDER_LINE "folder                             2026-12-28 14:30  "
#define LINK_LINE   "link                               2026-12-28 14:30  "
#define NO_DATE     "folder                                               "
#define NO_DATE_LINK "link                                                 "

static void test_ls(void)
{
    PRINTS("ls",
           NO_DATE_LINK "bin    -> /rom/bin\n"
           NO_DATE "dev\n"
           NO_DATE_LINK "home   -> /sd/home\n"
           NO_DATE_LINK "lib    -> /rom/lib\n"
           NO_DATE "rom\n"
           NO_DATE "tmp\n");
    PRINTS("ls /dev", "nothing here\n");
    PRINTS("ls /tmp/empty", "nothing here\n");
    PRINTS("ls /tmp/music",
           "file                    0          2026-12-28 14:30  a~b         executable, read only\n"
           FOLDER_LINE "best\n"
           "file                    1          2026-12-28 14:30  line?end\n"
           "file            1,045,504          2026-12-28 23:59  song.mp3    read only\n"
           FOLDER_LINE "two words\n");
    CHECK(COLOR_OF("a~b") == COLOR_PROGRAM && COLOR_OF("song.mp3") == COLOR_NORMAL);
    CHECK(COLOR_OF("executable, ") == COLOR_DIM && COLOR_OF("two words") == COLOR_FOLDER);
    PRINTS("ls /tmp",
           LINK_LINE "best        -> /tmp/music/best\n"
           LINK_LINE "circle      -> circle\n"
           FOLDER_LINE "empty\n"
           LINK_LINE "file link   -> note\n"
           LINK_LINE "lost        -> /tmp/nowhere\n"
           FOLDER_LINE "music\n"
           "file                    3          2026-12-28 14:30  note\n"
           LINK_LINE "songs       -> music\n");
    CHECK(COLOR_OF("empty") == COLOR_FOLDER && COLOR_OF("songs") == COLOR_LINK);
    CHECK(COLOR_OF("-> music") == COLOR_DIM && COLOR_OF("link ") == COLOR_NORMAL);

    /* What isn't a folder. */
    PRINTS("ls /tmp/music/song.mp3",
           "file            1,045,504          2026-12-28 23:59  song.mp3   read only\n");
    PRINTS("ls /tmp/music/a~b",
           "file                    0          2026-12-28 14:30  a~b   executable, read only\n");
    PRINTS("ls /tmp/lost", LINK_LINE "lost   -> /tmp/nowhere\n");
    PRINTS("ls /tmp/circle", LINK_LINE "circle   -> circle\n");
    PRINTS("ls \"/tmp/file link\"", LINK_LINE "file link   -> note\n");
    PRINTS("ls /tmp/none", "!/tmp/none: no such file or folder\n");
    PRINTS("ls /none/x", "!/none/x: no such file or folder\n");
    PRINTS("ls /tmp/note/x", "!/tmp/note/x: not a folder\n");
    PRINTS("ls /none", "!/none: no such file or folder\n");

    /* In the current folder, and through a link. */
    PRINTS("cd /tmp/songs", "");
    PRINTS("ls best", "nothing here\n");
    PRINTS("ls ../songs/../empty", "nothing here\n");
    PRINTS("ls ../note", "file                    3          2026-12-28 14:30  note\n");
    PRINTS("cd", "");

    /* In the time zone of the clock. */
    clock_set_zone(-15 * 60);
    PRINTS("ls /tmp/note", "file                    3          2026-12-27 23:30  note\n");
    clock_set_zone(0);
}

/* ---- Things of a module that aren't files ---- */

static Error list_things(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    if (*inside)
        return ERROR_NOT_FOUND;
    Error e = names_add(names, "events", &(Details){ .type = RESOURCE_FOLDER });
    return e == OK ? names_add(names, "bare", NULL) : e;
}

static Error get_things(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    if (strcmp(key, "bare") == 0) {
        value->type = DB_OBJECT;
        return OK;
    }
    return ERROR_NOT_FOUND;
}

static Error open_things(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER, .list = list_things, .get = get_things };
    static Resource events = { .type = RESOURCE_STREAM };

    (void)instance;
    (void)how;
    if (*inside && strcmp(inside, "events") != 0)
        return ERROR_FILE_NOT_FOUND;
    *resource = *inside ? &events : &folder;
    return OK;
}

/* A device that is a stream itself. */
static Error open_stream(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource stream = { .type = RESOURCE_STREAM };

    (void)instance;
    (void)how;
    *resource = &stream;
    return *inside ? ERROR_FILE_NOT_FOLDER : OK;
}

static void test_module(void)
{
    Place *things = resolver_add("things", open_things, NULL);
    Place *mice = resolver_add("mice", open_stream, NULL);

    PRINTS("ls /dev/mice", "stream                                               mice\n");
    CHECK(COLOR_OF("mice") == COLOR_DEVICE);
    PRINTS("ls /dev/things/events", "stream                                               events\n");
    PRINTS("ls /dev/things", NULL);
    CHECK(printed("  bare\n") && printed("  events\n")); /* one that says nothing of itself */
    PRINTS("cd /dev/mice", "!/dev/mice: not a folder\n");
    resolver_remove(mice);
    resolver_remove(things);
}

/* ---- Many names ---- */

#define MANY 1000

/* Names of this many characters, not in their order. */
static void make_many(const char *folder, int length)
{
    char path[64], name[200];

    begin("/tmp");
    CHECK(db_set_empty(db, folder, DB_OBJECT) == OK);
    CHECK(db_set_text(db, key_of(folder, "type"), "folder") == OK);
    end();
    snprintf(path, sizeof path, "/tmp/%s", folder);
    begin(path);
    for (int i = 0; i < MANY; i++) {
        snprintf(name, sizeof name, "%0*d", length, i * 7 % MANY);
        add(name, NULL);
        if (i % 100 == 99)
            CHECK(db_flush(db) == OK);
    }
    end();
}

static void test_many(void)
{
    static char wanted[80];
    int right = 0;

    make_many("many", 4);
    make_many("long", 150);
    PRINTS("ls /tmp/many", NULL);
    const char *line = last_output.text, *next;
    for (int i = 0; i < MANY && line; i++, line = next) {
        snprintf(wanted, sizeof wanted, FOLDER_LINE "%04d\n", i);
        next = after_text(line, wanted);
        right += next != NULL;
    }
    CHECK(right == MANY && line == last_output.text + last_output.size);
    PRINTS("ls /tmp/long", NULL);
    CHECK(printed("(the rest didn't fit in "));
}

/* ---- Tab ---- */

static KshellLine line;

/* As in test/kshell/command.c, with the cursor at the end. several: what a second Tab lists. */
static void check_tab(int at, const char *before, const char *after, const char *several)
{
    line_set(&line, before);
    TabResult result = command_complete(kshell_commands, &line);
    test_check(strcmp(line.text, after) == 0, __FILE__, at, line.text);
    test_check((result == TAB_SEVERAL) == (several != NULL), __FILE__, at, "several");
    if (!several)
        return;
    output_clear();
    command_list(kshell_commands, &line);
    OutputText output = output_text();
    test_check(output.size == strlen(several) && memcmp(output.text, several, output.size) == 0,
               __FILE__, at, "the list");
}
#define TAB(before, after, several) check_tab(__LINE__, before, after, several)

static void test_tab(void)
{
    TAB("cd /t", "cd /tmp/", NULL);
    TAB("cd t", "cd tmp/", NULL);
    TAB("ls /", "ls /", "/bin  /dev/  /home  /lib  /rom/  /tmp/  \n");
    TAB("ls /tmp/n", "ls /tmp/note ", NULL);
    TAB("ls /tmp/fi", "ls \"/tmp/file link\" ", NULL);
    TAB("ls /tmp/music/t", "ls \"/tmp/music/two words/", NULL);
    TAB("ls \"/tmp/music/two words/", "ls \"/tmp/music/two words/", NULL);
    TAB("ls /tmp/songs/s", "ls /tmp/songs/song.mp3 ", NULL); /* through a link */
    TAB("ls /tmp/music/../e", "ls /tmp/music/../empty/", NULL);
    TAB("ls /tmp/music/l", "ls /tmp/music/l", NULL); /* a line end can't be typed */
    TAB("ls /tmp/empty/", "ls /tmp/empty/", NULL);
    TAB("ls /tmp/none/", "ls /tmp/none/", NULL);
    TAB("ls /tmp/note/", "ls /tmp/note/", NULL);
    TAB("ls /tmp/n x", "ls /tmp/n x", NULL);
    TAB("ls /tmp/many/0123", "ls /tmp/many/0123/", NULL);
    PRINTS("cd /tmp/music", "");
    line_set(&line, "ls ");
    CHECK(command_complete(kshell_commands, &line) == TAB_SEVERAL);
    output_clear(); /* the order is the folder's */
    command_list(kshell_commands, &line);
    last_output = output_text();
    CHECK(printed("best/  ") && printed("two words/  ") && printed("a~b  ") && !printed("line"));
    TAB("ls b", "ls best/", NULL);
    TAB("ls ../e", "ls ../empty/", NULL);
    PRINTS("cd", "");
}

/* Who stops in the middle, and starts again, leaves nothing open. */
static void test_tab_again(void)
{
    CHECK(complete_path("/tmp/", 0) != NULL);
    CHECK(complete_path("/tmp/", 1) != NULL);
    const char *first = complete_path("/tmp/m", 0);
    CHECK(first && strncmp(first, "/tmp/m", 6) == 0);
    for (unsigned n = 1; complete_path("/tmp/m", n); n++)
        ;
    CHECK(complete_path("/tmp/m", 9) == NULL);
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    rom_init();
    make_files();
    PRINTS("cd", NULL); /* the first one takes memory for the test, and keeps it */
    free_before = mem_free_size();
    test_cd();
    test_ls();
    test_module();
    CHECK(mem_free_size() == free_before);
    test_many();
    free_before = mem_free_size();
    PRINTS("ls /tmp/many", NULL);
    test_tab();
    test_tab_again();
    CHECK(mem_free_size() == free_before);
    test_end();
}

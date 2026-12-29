/* Kshell's set with paths, unset, rm and mkdir: on /tmp, and on a database of the test. */
#include "database.h"
#include "kshell/output.h"
#include "ramdisk.h"
#include "rom.h"
#include "stream.h"

/* ---- Files ---- */

static void put_file(const char *path, const char *text)
{
    Stream *stream;

    CHECK(stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, FOREVER) == OK);
    if (*text)
        CHECK(stream_write(stream, text, strlen(text), NULL, FOREVER) == OK);
    CHECK(stream_close(stream) == OK);
}

static bool file_is(const char *path, const char *wanted)
{
    static char text[1024];
    size_t got = 0;
    Stream *stream;

    if (stream_open(path, OPEN_READ, &stream, FOREVER) != OK)
        return false;
    stream_read(stream, text, sizeof text, &got, FOREVER);
    stream_close(stream);
    if (got == strlen(wanted) && memcmp(text, wanted, got) == 0)
        return true;
    test_print("the file has:\n");
    text[got < sizeof text ? got : sizeof text - 1] = '\0';
    test_print(text);
    return false;
}

static bool exists(const char *path)
{
    ResourceType type;

    return path_type(path, &type) == OK;
}

static void add_link(const char *name, const char *to)
{
    static char key[64];
    Database *db;

    CHECK(db_open("/tmp", OPEN_WRITE, &db, NULL, FOREVER) == OK);
    CHECK(db_set_empty(db, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_text(db, key, "link") == OK);
    snprintf(key, sizeof key, "%s/to", name);
    CHECK(db_set_text(db, key, to) == OK);
    CHECK(db_close(db) == OK);
}

/* ---- /dev/test/values: volume goes from 0 to 100, and /dev/test/fixed can't be changed ---- */

static int64_t volume = 10;
static int updates;

static Error list_values(Resource *resource, const char *inside, Names *names)
{
    (void)resource;
    return *inside ? ERROR_NOT_FOUND : names_add(names, "volume", NULL);
}

static Error get_value(Resource *resource, const char *key, DbValue *value)
{
    (void)resource;
    if (strcmp(key, "volume") != 0)
        return ERROR_NOT_FOUND;
    value->type = DB_INT;
    value->integer = volume;
    return OK;
}

static Error update_values(Resource *resource, const DbChange *changes)
{
    (void)resource;
    updates++;
    for (const DbChange *c = changes; c->action; c++)
        if (c->action != DB_SET || strcmp(c->key, "volume") != 0 || c->value.integer < 0 ||
            c->value.integer > 100)
            return ERROR_BAD_REQUEST;
    volume = changes->value.integer / 2 * 2; /* only even ones */
    return OK;
}

static Error open_test(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER };
    static Resource values = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value,
                               .update = update_values };
    static Resource fixed = { .type = RESOURCE_DATABASE, .list = list_values, .get = get_value };
    static Resource block = { .type = RESOURCE_BLOCK };

    (void)instance;
    (void)how;
    *resource = !*inside                        ? &folder
                : strcmp(inside, "values") == 0 ? &values
                : strcmp(inside, "fixed") == 0  ? &fixed
                : strcmp(inside, "block") == 0  ? &block
                                                : NULL;
    return *resource ? OK : ERROR_FILE_NOT_FOUND;
}

/* ---- set ---- */

#define KEYS "yes = true\nwhole = 1\ndecimal = 1.5\ntext = \"a\"\nlist = [1, 2]\n\n[part]\nx = 1\n"

/* Neither the file nor its other values change. */
#define REFUSES(command, wanted) \
    do { \
        PRINTS(command, wanted); \
        CHECK(file_is("/tmp/a.toml", KEYS)); \
    } while (0)

static void test_set_refused(void)
{
    put_file("/tmp/a.toml", KEYS);
    REFUSES("set /tmp/a.toml yes 1", "!yes is true or false\n");
    REFUSES("set /tmp/a.toml yes True", "!yes is true or false\n");
#define NOT_WHOLE "!whole is a whole number, of at most 64 bits\n"
    REFUSES("set /tmp/a.toml whole 1.5", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole abc", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole \"\"", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole -", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole 0x", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole 12a", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole 1_0", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole \" 1\"", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole 9223372036854775808", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole -9223372036854775809", NOT_WHOLE);
    REFUSES("set /tmp/a.toml whole 0x8000000000000000", NOT_WHOLE);
    REFUSES("set /tmp/a.toml decimal x", "!decimal is a number\n");
    REFUSES("set /tmp/a.toml decimal .", "!decimal is a number\n");
    REFUSES("set /tmp/a.toml decimal 1e", "!decimal is a number\n");
    REFUSES("set /tmp/a.toml decimal inf", "!decimal is a number\n");
    REFUSES("set /tmp/a.toml decimal nan", "!decimal is a number\n");
    REFUSES("set /tmp/a.toml decimal 1e999", "!decimal is a number\n");
    REFUSES("set /tmp/a.toml list 1", "!list is a list; use edit\n");
    REFUSES("set /tmp/a.toml part 1", "!part is an object, with values inside; use edit\n");
    REFUSES("set /tmp/a.toml none/x 1", "!none/x wasn't set: no such thing\n");
    REFUSES("set /tmp/a.toml list/7 1", "!list/7 wasn't set: no such thing\n");
    REFUSES("set /tmp/a.toml whole/x 1", NULL);
    CHECK(printed("whole/x wasn't set: "));
#define NOT_KEY(key) "!\"" key "\" isn't a key: names with / between them, and ~0 for a ~\n"
    REFUSES("set /tmp/a.toml \"\" 1", NOT_KEY(""));
    REFUSES("set /tmp/a.toml a//b 1", NOT_KEY("a//b"));
    REFUSES("set /tmp/a.toml /whole 1", NOT_KEY("/whole"));
    REFUSES("set /tmp/a.toml a~b 1", NOT_KEY("a~b"));
    REFUSES("set /tmp/a.toml whole", "!usage: set PATH KEY VALUE\n");
    REFUSES("set /tmp/a.toml", "!usage: set PART.VALUE|PATH TEXT...\n");
    REFUSES("set /tmp/a.toml text a b", "!a text with spaces goes between quotes\n");
    PRINTS("set /tmp/none.toml a 1", "!/tmp/none.toml: no such file or folder\n");
    CHECK(!exists("/tmp/none.toml"));
}

static void test_set(void)
{
    put_file("/tmp/a.toml", KEYS);
    PRINTS("set /tmp/a.toml yes no", "yes is false\n");
    PRINTS("set /tmp/a.toml yes true", "yes is true\n");
    PRINTS("set /tmp/a.toml yes false", "yes is false\n");
    PRINTS("set /tmp/a.toml yes yes", "yes is true\n");
    PRINTS("set /tmp/a.toml whole 9223372036854775807", "whole is 9223372036854775807\n");
    PRINTS("set /tmp/a.toml whole -9223372036854775808", "whole is -9223372036854775808\n");
    PRINTS("set /tmp/a.toml whole 0x7fffffffffffffff", "whole is 9223372036854775807\n");
    PRINTS("set /tmp/a.toml whole -0", "whole is 0\n");
    PRINTS("set /tmp/a.toml whole 0X1f", "whole is 31\n");
    PRINTS("set /tmp/a.toml decimal 2", "decimal is 2.0\n");
    PRINTS("set /tmp/a.toml decimal -.5", "decimal is -0.5\n");
    PRINTS("set /tmp/a.toml decimal 0x10", "decimal is 16.0\n");
    PRINTS("set /tmp/a.toml decimal 1e-3", "decimal is 0.001\n");
    PRINTS("set /tmp/a.toml text 40", "text is \"40\"\n");
    PRINTS("set /tmp/a.toml text true", "text is \"true\"\n");
    PRINTS("set /tmp/a.toml text \"\"", "text is \"\"\n");
    PRINTS("set /tmp/a.toml text \"two words\"", "text is \"two words\"\n");
    PRINTS("set /tmp/a.toml part/x 2", "part/x is 2\n");
    PRINTS("set /tmp/a.toml list/0 5", "list/0 is 5\n");
    PRINTS("set /tmp/a.toml list/- 6", "list/2 is 6\n");
    PRINTS("set /tmp/a.toml list/3 7", "list/3 is 7\n");
    PRINTS("set /tmp/a.toml part/- 8", "part/- is 8\n"); /* a name as any other */
    CHECK(file_is("/tmp/a.toml", "yes = true\nwhole = 31\ndecimal = 0.001\ntext = \"two words\"\n"
                                 "list = [5, 2, 6, 7]\n\n[part]\nx = 2\n- = 8\n"));

    /* New ones, by how they look. */
    put_file("/tmp/a.toml", "");
    PRINTS("set /tmp/a.toml a true", "a is true\n");
    PRINTS("set /tmp/a.toml b yes", "b is \"yes\"\n");
    PRINTS("set /tmp/a.toml c -7", "c is -7\n");
    PRINTS("set /tmp/a.toml d 1.0", "d is 1.0\n");
    PRINTS("set /tmp/a.toml e 192.168.1.1", "e is \"192.168.1.1\"\n");
    PRINTS("set /tmp/a.toml f inf", "f is \"inf\"\n");
    PRINTS("set /tmp/a.toml g~1h ~", "g~1h is \"~\"\n");
    PRINTS("set /tmp/a.toml i 9223372036854775808", "i is 9.223372036854776e+18\n");
    CHECK(file_is("/tmp/a.toml", "a = true\nb = \"yes\"\nc = -7\nd = 1.0\ne = \"192.168.1.1\"\n"
                                 "f = \"inf\"\n\"g/h\" = \"~\"\ni = 9.223372036854776e+18\n"));

    /* From the current folder. */
    put_file("/tmp/a.toml", "");
    PRINTS("cd /tmp", "");
    PRINTS("set ./a.toml k 1", "k is 1\n");
    PRINTS("set a.toml k 2", "!a: no such driver or module; show lists them\n"
                             "!a path needs a /, such as ./a.toml\n");
    PRINTS("cd", "");
    CHECK(file_is("/tmp/a.toml", "k = 1\n"));

    /* JSON, where a null is as a new key. */
    put_file("/tmp/a.json", "{\"a\": null, \"list\": []}");
    PRINTS("set /tmp/a.json a 5", "a is 5\n");
    PRINTS("set /tmp/a.json list/- x", "list/0 is \"x\"\n");
    CHECK(file_is("/tmp/a.json", "{\n  \"a\": 5,\n  \"list\": [\n    \"x\"\n  ]\n}\n"));
    put_file("/tmp/list.json", "[1]");
    PRINTS("set /tmp/list.json - 2", "1 is 2\n");
}

static void test_set_bad_text(void)
{
    put_file("/tmp/bad.toml", "a = 1\nb = \n");
    PRINTS("set /tmp/bad.toml a 2", "!/tmp/bad.toml, line 2: not valid TOML\n");
    PRINTS("unset /tmp/bad.toml a", "!/tmp/bad.toml, line 2: not valid TOML\n");
    CHECK(file_is("/tmp/bad.toml", "a = 1\nb = \n"));
    put_file("/tmp/bad.JSON", "{\n\n\"a\" 1}");
    PRINTS("set /tmp/bad.JSON a 2", "!/tmp/bad.JSON, line 3: not valid JSON\n");
    add_link("bad-link", "/tmp/bad.JSON");
    PRINTS("set /tmp/bad-link a 2", "!/tmp/bad-link, line 3: not valid JSON\n");
}

static void test_set_module(void)
{
    PRINTS("set /dev/test/values volume 40", "volume is 40\n");
    PRINTS("set /dev/test/values volume 51", "volume is 50\n"); /* what it really has */
    updates = 0;
    PRINTS("set /dev/test/values volume 101", "!volume wasn't set: bad request\n");
    CHECK(volume == 50 && updates == 1); /* the close doesn't try again */
    PRINTS("unset /dev/test/values volume", "!volume wasn't removed: bad request\n");
    CHECK(volume == 50 && updates == 2);
    PRINTS("set /dev/test/fixed volume 1", NULL);
    CHECK(printed("read-only") && updates == 2);
    PRINTS("set /dev/test/block volume 1", "!/dev/test/block: of another type\n");

    /* A folder is a database too. */
    put_file("/tmp/f", "x");
    PRINTS("set /tmp f/read_only true", "f/read_only is true\n");
    PRINTS("set /tmp f/size 5", "!f/size wasn't set: bad request\n");
    PRINTS("set /tmp f/read_only no", "f/read_only is false\n");
    PRINTS("set /tmp f 5", "!f is an object, with values inside; use edit\n");
}

/* ---- unset ---- */

static void test_unset(void)
{
    put_file("/tmp/a.toml", KEYS);
    PRINTS("unset /tmp/a.toml none", "!none: no such key\n");
    PRINTS("unset /tmp/a.toml list/9", "!list/9: no such key\n");
    PRINTS("unset /tmp/a.toml \"\"", NOT_KEY(""));
    PRINTS("unset /tmp/a.toml", "!usage: unset PATH KEY\n");
    CHECK(file_is("/tmp/a.toml", KEYS));
    PRINTS("unset /tmp/a.toml whole", "");
    PRINTS("unset /tmp/a.toml list/0", "");
    PRINTS("unset /tmp/a.toml part", "");
    CHECK(file_is("/tmp/a.toml", "yes = true\ndecimal = 1.5\ntext = \"a\"\nlist = [2]\n"));
    PRINTS("unset /tmp a.toml", "!/tmp: is a folder; rm removes files\n");
    CHECK(exists("/tmp/a.toml"));
    PRINTS("unset /tmp/none a", "!/tmp/none: no such file or folder\n");
}

/* ---- rm and mkdir ---- */

static void test_mkdir(void)
{
    PRINTS("mkdir /tmp/d", "");
    PRINTS("ls /tmp/d", "nothing here\n");
    PRINTS("mkdir /tmp/d", "!/tmp/d: already exists\n");
    PRINTS("mkdir /tmp/a.toml", "!/tmp/a.toml: already exists\n");
    PRINTS("mkdir /tmp/none/d", "!/tmp/none/d: no such file or folder\n");
    PRINTS("mkdir /tmp/a.toml/d", "!/tmp/a.toml/d: not a folder\n");
    PRINTS("mkdir /", "!/: already exists\n");
    PRINTS("mkdir /rom/d", NULL);
    CHECK(printed("/rom/d: "));
    PRINTS("mkdir /new", "!/new: read-only\n");
    PRINTS("cd /tmp/d", "");
    PRINTS("mkdir \"two words\"", "");
    PRINTS("mkdir a~b/", "");
    PRINTS("mkdir .", "!/tmp/d: already exists\n");
    PRINTS("cd", "");
    CHECK(exists("/tmp/d/two words") && exists("/tmp/d/a~b"));
}

#define NO_NAME(word) "!\"" word "\": rm needs the name of what to remove\n"

static void test_rm(void)
{
    PRINTS("rm /tmp/d", "!/tmp/d: folder not empty\n");
    PRINTS("rm /tmp/d/a~b", "");
    PRINTS("rm \"/tmp/d/two words/\"", "");
    PRINTS("cd /tmp/d", "");
    PRINTS("rm .", NO_NAME("."));
    PRINTS("rm ..", NO_NAME(".."));
    PRINTS("rm ../", NO_NAME("../"));
    PRINTS("rm \"\"", NO_NAME(""));
    PRINTS("rm /", NO_NAME("/"));
    PRINTS("rm x/..", NO_NAME("x/.."));
    PRINTS("rm x", "!/tmp/d/x: no such file or folder\n");
    CHECK(exists("/tmp/d"));
    PRINTS("rm ../d", ""); /* the current folder */
    PRINTS("ls", "!/tmp/d: no such file or folder\n");
    PRINTS("cd", "");

    put_file("/tmp/a.toml", "title = 1\n");
    PRINTS("rm /tmp/a.toml/title", "!/tmp/a.toml/title: not a folder\n");
    CHECK(file_is("/tmp/a.toml", "title = 1\n"));
    add_link("link", "/tmp/a.toml");
    PRINTS("rm /tmp/link", "");
    CHECK(!exists("/tmp/link") && exists("/tmp/a.toml"));
    PRINTS("set /tmp a.toml/read_only true", "a.toml/read_only is true\n");
    PRINTS("rm /tmp/a.toml", "!/tmp/a.toml: read-only\n");
    PRINTS("set /tmp a.toml/read_only false", "a.toml/read_only is false\n");
    PRINTS("rm /tmp/a.toml", "");
    CHECK(!exists("/tmp/a.toml"));
    PRINTS("rm /tmp/none/x", "!/tmp/none/x: no such file or folder\n");
    PRINTS("rm /tmp", "!/tmp: read-only\n");
    PRINTS("rm", "!usage: rm PATH\n");
    PRINTS("rm /tmp/a /tmp/b", "!usage: rm PATH\n");
}

/* ---- Tab ---- */

static void check_tab(int at, const char *before, const char *after)
{
    static KshellLine line;

    line_set(&line, before);
    command_complete(kshell_commands, &line);
    test_check(strcmp(line.text, after) == 0, __FILE__, at, line.text);
}
#define TAB(before, after) check_tab(__LINE__, before, after)

static void test_tab(void)
{
    static char text[3000];
    size_t size = 0;

    /* A text and a name that are longer than anything here. */
    size += (size_t)snprintf(text, sizeof text, "long = \"%0900d\"\n%01000d = 1\n", 0, 0);
    snprintf(text + size, sizeof text - size,
             "volume = 1\n\"a~b/c\" = 1\n\"two words\" = 2\n\"x\\ty\" = 1\n[[players]]\nname = \"Ana\"\n"
             "[players.home]\nstreet = 1\n");
    put_file("/tmp/tab.toml", text);
    TAB("set /tmp/ta", "set /tmp/tab.toml ");
    TAB("set /tmp/tab.toml vo", "set /tmp/tab.toml volume ");
    TAB("set /tmp/tab.toml lo", "set /tmp/tab.toml long ");
    TAB("set /tmp/tab.toml a", "set /tmp/tab.toml a~0b~1c ");
    TAB("set /tmp/tab.toml tw", "set /tmp/tab.toml \"two words\" ");
    TAB("set /tmp/tab.toml x", "set /tmp/tab.toml x");
    TAB("set /tmp/tab.toml pl", "set /tmp/tab.toml players/");
    TAB("set /tmp/tab.toml players/", "set /tmp/tab.toml players/0/");
    TAB("set /tmp/tab.toml players/0/h", "set /tmp/tab.toml players/0/home/");
    TAB("set /tmp/tab.toml players/0/home/", "set /tmp/tab.toml players/0/home/street ");
    TAB("set /tmp/tab.toml volume/", "set /tmp/tab.toml volume/");
    TAB("set /tmp/tab.toml /vo", "set /tmp/tab.toml /vo");
    TAB("set /tmp/tab.toml volume vo", "set /tmp/tab.toml volume vo");
    TAB("set /tmp/none vo", "set /tmp/none vo");
    TAB("set /tmp tab.toml/re", "set /tmp tab.toml/read_only ");
    TAB("unset /tmp/ta", "unset /tmp/tab.toml ");
    TAB("unset /tmp/tab.toml vo", "unset /tmp/tab.toml volume ");
    TAB("rm /tmp/ta", "rm /tmp/tab.toml ");
    TAB("mkdir /tm", "mkdir /tmp/");
    TAB("rm /tmp/tab.toml /tm", "rm /tmp/tab.toml /tm");
    PRINTS("rm /tmp/tab.toml", "");
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    rom_init();
    Place *test = resolver_add("test", open_test, NULL);
    put_file("/tmp/a.toml", "");
    PRINTS("set /tmp/a.toml a 1", "a is 1\n");
    PRINTS("rm /tmp/a.toml", "");
    size_t free_before = mem_free_size();

    test_set_refused();
    test_set();
    test_set_bad_text();
    test_set_module();
    test_unset();
    test_mkdir();
    test_rm();
    test_tab();
    PRINTS("rm /tmp/a.json", "");
    PRINTS("rm /tmp/list.json", "");
    PRINTS("rm /tmp/bad.toml", "");
    PRINTS("rm /tmp/bad.JSON", "");
    PRINTS("rm /tmp/bad-link", "");
    PRINTS("rm /tmp/f", "");
    PRINTS("ls /tmp", "nothing here\n");
    CHECK(mem_free_size() == free_before);
    resolver_remove(test);
    test_end();
}

/* The resolver, with a module of the test's own and the files of ramdisk. */
#include "resolver.h"

#include "database.h"
#include "part.h"
#include "ramdisk.h"
#include "resource-files.h"
#include "stream.h"
#include "test.h"

#define LONGEST 1023

/* ---- /dev/fake: a module with folders in folders, and links ---- */

/* number tells the resources of one kind apart: 12 for all that is in /dev/fake/12. */
typedef struct {
    Resource resource;
    int number;
    const char *target;
    int opens, closes;
} Fake;

static atomic_bool waits;   /* the open of /dev/fake/slow waits while it is set */
static atomic_bool waiting; /* and it does */
static int fake_opens;      /* how many are open of all */

static Error give_target(Resource *resource, char *path, size_t size)
{
    CHECK(size > LONGEST);
    strcpy(path, ((Fake *)resource)->target);
    return OK;
}

static void close_fake(Resource *resource)
{
    ((Fake *)resource)->closes++;
    fake_opens--;
}

#define FAKE(resource_type, ...) \
    { .resource = { .type = resource_type, .target = give_target, .close = close_fake }, __VA_ARGS__ }

static struct {
    const char *inside;
    Fake fake;
} fakes[] = {
    { "", FAKE(RESOURCE_FOLDER, .number = 0) },
    { "settings", FAKE(RESOURCE_DATABASE, .number = 0) },
    { "stream", FAKE(RESOURCE_STREAM, .number = 0) },
    { "12", FAKE(RESOURCE_FOLDER, .number = 12) },
    { "12/info", FAKE(RESOURCE_DATABASE, .number = 12) },
    { "12/output", FAKE(RESOURCE_STREAM, .number = 12) },
    { "12/threads", FAKE(RESOURCE_FOLDER, .number = 12) },
    { "12/threads/2/state", FAKE(RESOURCE_DATABASE, .number = 12002) },
    { "player", FAKE(RESOURCE_LINK, .target = "12") },
    { "to tmp", FAKE(RESOURCE_LINK, .target = "/tmp/folder") },
    { "slow", FAKE(RESOURCE_BLOCK, .number = 0) },
};
#define FAKES (sizeof fakes / sizeof fakes[0])

static Error open_fake(void *instance, const char *inside, unsigned how, Resource **resource)
{
    CHECK(instance == fakes && how == OPEN_READ);
    if (strcmp(inside, "broken") == 0)
        return ERROR_NO_ANSWER;
    if (strcmp(inside, "slow") == 0) {
        atomic_store(&waiting, true);
        while (atomic_load(&waits))
            thread_sleep(1);
    }
    for (size_t i = 0; i < FAKES; i++) {
        size_t length = strlen(fakes[i].inside);

        if (strcmp(fakes[i].inside, inside) == 0) {
            fakes[i].fake.opens++;
            fake_opens++;
            *resource = &fakes[i].fake.resource;
            return OK;
        }
        if (fakes[i].fake.resource.type == RESOURCE_LINK && inside[length] == '/' &&
            strncmp(fakes[i].inside, inside, length) == 0)
            return ERROR_FILE_IS_LINK;
        if (fakes[i].fake.resource.type == RESOURCE_STREAM && inside[length] == '/' &&
            strncmp(fakes[i].inside, inside, length) == 0)
            return ERROR_FILE_NOT_FOLDER;
    }
    return ERROR_FILE_NOT_FOUND;
}

/* A device with nothing inside. */
static Error open_simple(void *instance, const char *inside, unsigned how, Resource **resource)
{
    (void)how;
    if (*inside)
        return ERROR_FILE_NOT_FOLDER;
    *resource = instance;
    return OK;
}

static Resource mouse = { .type = RESOURCE_STREAM };
static Resource disk = { .type = RESOURCE_BLOCK };

/* ---- Help ---- */

static FileTree *tmp(void)
{
    static ResourceFiles files;

    return files.root ? &files.tree : resource_files(&files, "/tmp", ramdisk_free);
}

static void check_error(int line, const char *path, Error expected)
{
    OpenResource *open;
    char text[160];
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e == expected && !open)
        return;
    snprintf(text, sizeof text, "%.60s: %s, expected: %s\n", path, error_text(e),
             error_text(expected));
    test_print(text);
    test_check(false, __FILE__, line, "the error of resolver_open");
}
#define FAILS(path, error) check_error(__LINE__, path, error)

/* number: of a Fake, or -1 for what isn't one. */
static void check_found(int line, const char *path, ResourceType type, int number)
{
    OpenResource *open;
    Resource *resource = NULL;
    Error e = resolver_open(path, OPEN_READ, &open);
    char text[160];
    bool right = false;

    if (e == OK && resolver_begin(open, &resource) == OK) {
        right = resource->type == type && (number < 0 || ((Fake *)resource)->number == number);
        resolver_end(open);
    }
    if (e == OK)
        resolver_close(open);
    if (right)
        return;
    snprintf(text, sizeof text, "%.60s: %s, type %d\n", path, error_text(e),
             resource ? (int)resource->type : -1);
    test_print(text);
    test_check(false, __FILE__, line, "what resolver_open gives");
}
#define FINDS(path, type, number) check_found(__LINE__, path, RESOURCE_##type, number)

static bool answers(const char *path, Error expected, const char *text)
{
    Part *part = part_find("resolver");
    char answer[200];
    Error e = part_action_run(part, part_action_find(part, "find"), &path, 1, answer,
                              sizeof answer);

    if (e == expected && strcmp(answer, text) == 0)
        return true;
    test_print(answer);
    return false;
}

/* The path leads to this one of /tmp, which the action find tells. */
static void check_file(int line, const char *path, const char *inside)
{
    static char answer[LONGEST + 200], ending[LONGEST + 1];
    Part *part = part_find("resolver");
    Error e = part_action_run(part, part_action_find(part, "find"), &path, 1, answer,
                              sizeof answer);

    snprintf(ending, sizeof ending, "/tmp%s%s", *inside ? "/" : "", inside);
    size_t length = strlen(ending), all = strlen(answer);
    if (e == OK && ((strcmp(path, ending) == 0 && !strstr(answer, ", at ")) ||
                    (all > length && strcmp(answer + all - length, ending) == 0)))
        return;
    test_print(e == OK ? answer : error_text(e));
    test_check(false, __FILE__, line, "the file that a path leads to");
}
#define IS_FILE(path, inside) check_file(__LINE__, path, inside)

static void put_file(const char *path)
{
    File *file;

    CHECK(tree_open(tmp(), path, OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_close(file) == OK);
}

static void put_link(const char *path, const char *target)
{
    CHECK(tree_create_link(tmp(), path, target) == OK);
}

/* ---- Tests ---- */

static void test_how(void)
{
    static const unsigned bad[] = { OPEN_CREATE, OPEN_NEW, OPEN_EMPTY, OPEN_END, 32 | OPEN_WRITE };
    OpenResource *open;

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(resolver_open("/tmp/how", bad[i], &open) == ERROR_BAD_REQUEST && !open);
    CHECK(resolver_open("/tmp/how", OPEN_WRITE | OPEN_CREATE | OPEN_END, &open) == OK);
    resolver_close(open);
    CHECK(tree_remove(tmp(), "how") == OK);
}

static void test_module(void)
{
    FINDS("/dev/fake", FOLDER, 0);
    FINDS("/dev/fake/settings", DATABASE, 0);
    FINDS("/dev/fake/stream", STREAM, 0);
    FINDS("/dev/fake/12", FOLDER, 12);
    FINDS("/dev/fake/12/info", DATABASE, 12);
    FINDS("/dev/fake/12/output", STREAM, 12);
    FINDS("/dev/fake/12/threads/2/state", DATABASE, 12002);
    FAILS("/dev/fake/13", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/fake/12/output/x", ERROR_FILE_NOT_FOLDER);
    FAILS("/dev/fake/broken", ERROR_NO_ANSWER);
    CHECK(fake_opens == 0);
}

typedef struct {
    Names names;
    char text[200];
    int most; /* names, and then an error */
} List;

static Error add_name(Names *names, const char *name, const Details *details)
{
    List *list = (List *)names;
    size_t used = strlen(list->text);

    CHECK(details && (details->type == RESOURCE_FOLDER || details->type == RESOURCE_LINK));
    if (list->most-- == 0)
        return ERROR_NO_MEMORY;
    snprintf(list->text + used, sizeof list->text - used, "%s ", name);
    return OK;
}

static bool lists(const char *path, int most, Error expected, const char *names)
{
    List list = { .names = { add_name }, .most = most };
    OpenResource *open;
    Resource *resource;

    CHECK(resolver_open(path, OPEN_READ, &open) == OK);
    CHECK(resolver_begin(open, &resource) == OK);
    Error e = resource->list(resource, "", &list.names);
    CHECK(resource->list(resource, "x", &list.names) == ERROR_NOT_FOUND);
    resolver_end(open);
    resolver_close(open);
    if (e == expected && strcmp(list.text, names) == 0)
        return true;
    test_print(list.text);
    return false;
}

static void test_own_folders(void)
{
    FINDS("/", FOLDER, -1);
    FINDS("/dev", FOLDER, -1);
    FINDS("/dev/mouse", STREAM, -1);
    FAILS("/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/nothing/x", ERROR_FILE_NOT_FOUND);
    FAILS("/mouse", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/dev", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/mouse/x", ERROR_FILE_NOT_FOLDER);
    FAILS("/dev/mous", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/mouse2", ERROR_FILE_NOT_FOUND);
    FAILS("/DEV", ERROR_FILE_NOT_FOUND);
    FAILS("/de", ERROR_FILE_NOT_FOUND);
    FAILS("/devi", ERROR_FILE_NOT_FOUND);
    CHECK(lists("/", -1, OK, "bin dev home lib tmp "));
    CHECK(lists("/dev", -1, OK, "fake mouse "));
    CHECK(lists("/dev", 1, ERROR_NO_MEMORY, "fake "));
}

static void test_files(void)
{
    CHECK(tree_create_folder(tmp(), "folder") == OK);
    CHECK(tree_create_folder(tmp(), "folder/deeper") == OK);
    put_file("file");
    put_file("folder/inside");
    put_file("folder/deeper/deepest");
    IS_FILE("/tmp", "");
    IS_FILE("/tmp/file", "file");
    IS_FILE("/tmp/folder", "folder");
    IS_FILE("/tmp/folder/deeper/deepest", "folder/deeper/deepest");
    FAILS("/tmp/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/nothing/x", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/file/x", ERROR_FILE_NOT_FOLDER);
}

/* "/tmp" and names of 9 letters, all with their "/", until it has this many bytes. */
static void fill_path(char *path, size_t length)
{
    strcpy(path, "/tmp");
    for (size_t i = 4; i < length; i++)
        path[i] = i % 10 == 4 ? '/' : 'a';
    path[length] = '\0';
}

static void test_cleaning(void)
{
    char path[LONGEST + 20];

    IS_FILE("//tmp///folder/./deeper/", "folder/deeper");
    IS_FILE("/tmp/", "");
    IS_FILE("/tmp/.", "");
    IS_FILE("/tmp/x/../file", "file"); /* x doesn't exist */
    IS_FILE("/tmp/folder/deeper/../../file", "file");
    IS_FILE("/../tmp", "");
    IS_FILE("/dev/../../../tmp/file", "file");
    FAILS("/tmp/...", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/..file", ERROR_FILE_NOT_FOUND);
    FINDS("/..", FOLDER, -1);
    FINDS("/tmp/..", FOLDER, -1);
    FINDS("///", FOLDER, -1);
    FAILS("", ERROR_FILE_BAD_NAME);
    FAILS("tmp", ERROR_FILE_BAD_NAME);
    FAILS("./tmp", ERROR_FILE_BAD_NAME);

    fill_path(path, LONGEST);
    FAILS(path, ERROR_FILE_NOT_FOUND);
    fill_path(path, LONGEST + 1);
    FAILS(path, ERROR_FILE_BAD_NAME);
    memset(path, '/', LONGEST + 1); /* what is cleaned away doesn't count */
    strcpy(path + LONGEST + 1, "tmp/file");
    FINDS(path, FILE, -1); /* too long for the action find */
}

static void test_links(void)
{
    char target[LONGEST + 1], path[40];

    put_link("last", "file");
    put_link("to folder", "folder");
    put_link("folder/up", "../file");
    put_link("folder/full", "/tmp/folder/deeper");
    put_link("folder/far", "../../tmp/./folder//deeper/");
    put_link("to fake", "/dev/fake/12/threads");
    put_link("to root", "/");
    put_link("to nothing", "none");
    put_link("to itself", "to itself");
    put_link("circle a", "circle b/x");
    put_link("circle b", "circle a");
    IS_FILE("/tmp/last", "file");
    FAILS("/tmp/last/x", ERROR_FILE_NOT_FOLDER);
    IS_FILE("/tmp/to folder", "folder");
    IS_FILE("/tmp/to folder/inside", "folder/inside");
    FAILS("/tmp/to folder/nothing", ERROR_FILE_NOT_FOUND);
    IS_FILE("/tmp/folder/up", "file");
    IS_FILE("/tmp/to folder/up", "file"); /* two in one path */
    IS_FILE("/tmp/to folder/full/deepest", "folder/deeper/deepest");
    IS_FILE("/tmp/folder/far/deepest", "folder/deeper/deepest");
    IS_FILE("/tmp/to folder/..", ""); /* not the folder above its target */
    FINDS("/tmp/to fake", FOLDER, 12);
    FINDS("/tmp/to fake/2/state", DATABASE, 12002);
    FINDS("/tmp/to root", FOLDER, -1);
    IS_FILE("/tmp/to root/tmp/to folder/inside", "folder/inside");
    FAILS("/tmp/to nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/to nothing/x", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/to itself", ERROR_FILE_TOO_MANY_LINKS);
    FAILS("/tmp/circle a", ERROR_FILE_TOO_MANY_LINKS);

    /* Those that find gives. */
    FINDS("/dev/fake/player", FOLDER, 12);
    FINDS("/dev/fake/player/output", STREAM, 12);
    IS_FILE("/dev/fake/to tmp", "folder");
    IS_FILE("/dev/fake/to tmp/full/deepest", "folder/deeper/deepest");

    put_link("chain 1", "file");
    for (char i = '2'; i <= '9'; i++) {
        char name[] = "chain ?", next[] = "chain ?";

        name[6] = i;
        next[6] = (char)(i - 1);
        put_link(name, next);
    }
    IS_FILE("/tmp/chain 8", "file");
    FAILS("/tmp/chain 9", ERROR_FILE_TOO_MANY_LINKS);

    /* The names after the link still fit, or not. */
    fill_path(target, LONGEST - 5);
    put_link("long", target);
    strcpy(path, "/tmp/long/1234");
    FAILS(path, ERROR_FILE_NOT_FOUND);
    strcat(path, "5");
    FAILS(path, ERROR_FILE_BAD_NAME);
}

static void test_names(void)
{
    static const char *const types[] = { "process", "settings", "net", "shared", "rom" };
    static const char *const paths[] = { "/proc", "/settings", "/net", "/shared", "/rom" };
    Place *known[5], *second, *third, *fourth;

    for (int i = 0; i < 5; i++) {
        FAILS(paths[i], ERROR_FILE_NOT_FOUND);
        CHECK((known[i] = resolver_add(types[i], open_simple, &disk)) != NULL);
        FINDS(paths[i], BLOCK, -1);
    }
    CHECK(lists("/", -1, OK, "bin dev home lib net proc rom settings shared tmp "));
    for (int i = 0; i < 5; i++)
        resolver_remove(known[i]);
    FAILS("/proc", ERROR_FILE_NOT_FOUND);

    /* The lowest free number, also when it isn't the last. */
    second = resolver_add("mouse", open_simple, &disk);
    third = resolver_add("mouse", open_simple, &disk);
    FINDS("/dev/mouse", STREAM, -1);
    FINDS("/dev/mouse2", BLOCK, -1);
    FINDS("/dev/mouse3", BLOCK, -1);
    resolver_remove(second);
    FAILS("/dev/mouse2", ERROR_FILE_NOT_FOUND);
    FINDS("/dev/mouse3", BLOCK, -1);
    second = resolver_add("mouse", open_simple, &mouse);
    FINDS("/dev/mouse2", STREAM, -1);
    fourth = resolver_add("mouse2", open_simple, &disk); /* another type with a name in use */
    FINDS("/dev/mouse22", BLOCK, -1);
    resolver_remove(fourth);
    resolver_remove(third);
    resolver_remove(second);
    for (int i = 0; i < 200; i++)
        resolver_remove(resolver_add("again", open_simple, &disk));
}

static void test_mount(void)
{
    Place *first = resolver_add("card", open_simple, &disk);
    Place *second = resolver_add("card", open_simple, &disk);

    FAILS("/card2", ERROR_FILE_NOT_FOUND);
    resolver_mount(second, open_fake, fakes);
    FAILS("/card", ERROR_FILE_NOT_FOUND);
    FINDS("/card2", FOLDER, 0);
    FINDS("/card2/player/output", STREAM, 12); /* the link stays in it */
    FINDS("/dev/card2", BLOCK, -1);
    CHECK(answers("/card2/player", OK, "/card2/player: folder, at /card2/12"));
    CHECK(lists("/", -1, OK, "bin card2 dev home lib tmp "));
    CHECK(lists("/dev", -1, OK, "card card2 fake mouse "));
    resolver_remove(second);
    FAILS("/card2", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/card2", ERROR_FILE_NOT_FOUND);
    FINDS("/dev/card", BLOCK, -1);
    resolver_remove(first);
}

/* A /rom with the folder bin, and x in it. */
static Error open_rom(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource folder = { .type = RESOURCE_FOLDER };

    (void)how;
    if (strcmp(inside, "bin/x") == 0)
        *resource = instance;
    else if (!*inside || strcmp(inside, "bin") == 0)
        *resource = &folder;
    else
        return ERROR_FILE_NOT_FOUND;
    return OK;
}

static bool text_is(Database *db, const char *key, const char *expected)
{
    char text[32] = "";

    return db_get_text(db, key, text, sizeof text, NULL) == OK && strcmp(text, expected) == 0;
}

/* Creating a file there, as the only one or also if there is one. */
static Error creates(const char *path, unsigned how)
{
    Stream *stream;
    Error e = stream_open(path, OPEN_WRITE | how, &stream, 0);

    if (e == OK)
        stream_close(stream);
    return e;
}

/* The links of "/", which are there whether their targets are or not. */
static void test_own_links(void)
{
    static const char *const names[] = { "bin", "lib", "home", "rom" }; /* and one that isn't a link */
    Database *root, *other;
    int64_t size;

    FAILS("/bin", ERROR_FILE_NOT_FOUND);
    FAILS("/bin/x", ERROR_FILE_NOT_FOUND);
    FAILS("/home/a/b", ERROR_FILE_NOT_FOUND);
    Place *rom = resolver_add("rom", open_rom, &disk);
    FINDS("/bin", FOLDER, -1);
    FINDS("/bin/", FOLDER, -1);
    FINDS("/bin/x", BLOCK, -1);
    FAILS("/bin/none", ERROR_FILE_NOT_FOUND);
    FAILS("/lib", ERROR_FILE_NOT_FOUND);
    IS_FILE("/bin/../tmp", "");
    put_link("to bin", "/bin");
    FINDS("/tmp/to bin", FOLDER, -1);
    FINDS("/tmp/to bin/x", BLOCK, -1);
    CHECK(answers("/bin/x", OK, "/bin/x: block, at /rom/bin/x"));
    FAILS("/bi", ERROR_FILE_NOT_FOUND);
    FAILS("/binx", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/bin", ERROR_FILE_NOT_FOUND);

    CHECK(db_open("/", OPEN_WRITE, &root, NULL, 0) == OK);
    CHECK(text_is(root, "bin/type", "link") && text_is(root, "bin/to", "/rom/bin"));
    CHECK(text_is(root, "lib/type", "link") && text_is(root, "lib/to", "/rom/lib"));
    CHECK(text_is(root, "home/type", "link") && text_is(root, "home/to", "/sd/home"));
    CHECK(text_is(root, "rom/type", "folder") && text_is(root, "dev/type", "folder"));
    CHECK(db_get_int(root, "bin/size", &size) == ERROR_NOT_FOUND);
    CHECK(!text_is(root, "rom/to", "") && !text_is(root, "none/type", ""));

    /* Nobody changes what is in "/". */
    CHECK(db_open("/tmp", OPEN_WRITE, &other, NULL, 0) == OK);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        CHECK(db_remove(root, names[i]) == ERROR_FILE_READ_ONLY);
        CHECK(db_move(root, names[i], root, "new", false) == ERROR_FILE_READ_ONLY);
        CHECK(db_move(root, names[i], other, "new", false) == ERROR_FILE_READ_ONLY);
        CHECK(db_set_empty(root, names[i], DB_OBJECT) == ERROR_FILE_READ_ONLY);
    }
    CHECK(db_set_empty(root, "new", DB_OBJECT) == ERROR_FILE_READ_ONLY);
    CHECK(db_close(other) == OK && db_close(root) == OK);
    CHECK(creates("/bin", OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(creates("/home", OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(creates("/new", OPEN_NEW) == ERROR_FILE_NOT_FOUND);
    CHECK(creates("/new", OPEN_CREATE) == ERROR_FILE_NOT_FOUND);
    resolver_remove(rom);
    CHECK(tree_remove(tmp(), "to bin") == OK);
}

/* The same thing opened twice is one, closed once. */
static void test_counting(void)
{
    OpenResource *one, *other, *stream;
    Resource *resource, *same;
    Fake *info = &fakes[4].fake;

    info->opens = info->closes = 0;
    CHECK(resolver_open("/dev/fake/12/info", OPEN_READ, &one) == OK);
    CHECK(resolver_open("/dev/fake/player/info", OPEN_READ, &other) == OK);
    CHECK(resolver_open("/dev/fake/stream", OPEN_READ, &stream) == OK);
    CHECK(one == other && one != stream && info->opens == 2);
    CHECK(resolver_begin(one, &resource) == OK && resolver_begin(other, &same) == OK);
    CHECK(resource == &info->resource && same == resource);
    resolver_end(one);
    resolver_end(other);
    resolver_close(one);
    CHECK(info->closes == 0 && resolver_begin(other, &same) == OK);
    resolver_end(other);
    resolver_close(other);
    CHECK(info->closes == 1);
    resolver_close(stream);
}

static bool part_lists(const char *expected)
{
    char text[300] = "";
    PartValue list;
    ValueData data[4];

    CHECK(part_value_find(part_find("resolver"), "places", &list));
    for (unsigned i = 0; part_value_item(&list, i, data, 4) == ITEM_OK; i++) {
        size_t used = strlen(text);
        snprintf(text + used, sizeof text - used, "%s %s %s %u, ", data[0].text, data[1].text,
                 data[2].text, (unsigned)data[3].number);
    }
    if (strcmp(text, expected) == 0)
        return true;
    test_print(text);
    return false;
}

static void test_part(void)
{
    Place *card = resolver_add("card", open_simple, &disk);
    OpenResource *open;

    resolver_mount(card, open_fake, fakes);
    CHECK(resolver_open("/card/12", OPEN_READ, &open) == OK);
    CHECK(part_lists("/tmp  tmp 0, /dev/fake  fake 0, /dev/mouse  mouse 0, "
                     "/dev/card /card card 1, "));
    resolver_close(open);
    resolver_remove(card);
    CHECK(answers("/tmp", OK, "/tmp: folder"));
    CHECK(answers("/tmp/file", OK, "/tmp/file: file"));
    CHECK(answers("/tmp/to folder/inside", OK,
                  "/tmp/to folder/inside: file, at /tmp/folder/inside"));
    CHECK(answers("/", OK, "/: folder"));
    CHECK(answers("/dev/mouse", OK, "/dev/mouse: stream"));
    CHECK(answers("/nothing", ERROR_FILE_NOT_FOUND, ""));
    CHECK(answers("tmp", ERROR_FILE_BAD_NAME, ""));
}

/* ---- A device that goes away ---- */

static atomic_bool removed;

static void remove_place(void *arg)
{
    resolver_remove(arg);
    atomic_store(&removed, true);
}

static void test_removing(void)
{
    Place *place = resolver_add("gone", open_fake, fakes);
    OpenResource *info, *twice, *stream;
    Resource *resource;

    CHECK(resolver_open("/dev/gone/12/info", OPEN_READ, &info) == OK);
    CHECK(resolver_open("/dev/gone/12/info", OPEN_READ, &twice) == OK);
    CHECK(resolver_open("/dev/gone/stream", OPEN_READ, &stream) == OK);
    fakes[4].fake.closes = 0;
    fake_opens = 3;

    /* It waits for the call, and meanwhile nothing new begins. */
    CHECK(resolver_begin(info, &resource) == OK);
    CHECK(thread_create("remove", remove_place, place, 8192, PRIORITY_NORMAL));
    WAIT_SOON(resolver_begin(stream, &resource) == ERROR_GONE || (resolver_end(stream), false));
    FAILS("/dev/gone", ERROR_FILE_NOT_FOUND);
    thread_sleep(20);
    CHECK(!atomic_load(&removed) && fakes[4].fake.closes == 0);
    resolver_end(info);
    WAIT_SOON(atomic_load(&removed));
    CHECK(atomic_load(&removed) && fakes[4].fake.closes == 1 && fake_opens == 1);
    fake_opens = 0; /* info was opened twice and closed once */

    /* What was open stays for who has it. */
    CHECK(resolver_begin(info, &resource) == ERROR_GONE);
    place = resolver_add("gone", open_fake, fakes);
    CHECK(resolver_begin(info, &resource) == ERROR_GONE);
    resolver_close(info);
    CHECK(resolver_begin(twice, &resource) == ERROR_GONE);
    resolver_close(twice);
    resolver_close(stream);
    CHECK(fakes[4].fake.closes == 1);
    resolver_remove(place);
}

/* ---- Several threads ---- */

static atomic_bool stop_finding;
static atomic_int finders, found_count;

static void keep_finding(void *arg)
{
    (void)arg;
    while (!atomic_load(&stop_finding)) {
        OpenResource *open;
        Resource *resource;
        Error e = resolver_open("/dev/comes", OPEN_READ, &open);

        CHECK(e == OK || e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE);
        if (e == OK) {
            e = resolver_begin(open, &resource);
            CHECK(e == OK ? resource == &disk : e == ERROR_GONE);
            if (e == OK)
                resolver_end(open);
            resolver_close(open);
            atomic_fetch_add(&found_count, 1);
        }
        FINDS("/tmp/to folder/full/deepest", FILE, -1);
        thread_sleep(0);
    }
    atomic_fetch_sub(&finders, 1);
}

static void test_threads(void)
{
    Place *place;

    atomic_store(&finders, 2);
    for (int i = 0; i < 2; i++)
        CHECK(thread_create("finder", keep_finding, NULL, 16384, PRIORITY_NORMAL));
    for (int i = 0; i < 300; i++) {
        place = resolver_add("comes", open_simple, &disk);
        if (i % 10 == 0)
            thread_sleep(1);
        resolver_remove(place);
        if (i % 10 == 5)
            thread_sleep(1);
    }
    place = resolver_add("comes", open_simple, &disk);
    int before = atomic_load(&found_count);
    WAIT_SOON(atomic_load(&found_count) > before);
    CHECK(atomic_load(&found_count) > before);
    atomic_store(&stop_finding, true);
    WAIT_SOON(atomic_load(&finders) == 0);
    CHECK(atomic_load(&finders) == 0);
    resolver_remove(place);
}

static atomic_bool slow_ended;

static void find_slow(void *arg)
{
    (void)arg;
    FINDS("/dev/fake/slow", BLOCK, 0);
    atomic_store(&slow_ended, true);
}

/* An open that takes long holds nobody but its own module. */
static void test_waiting(void)
{
    atomic_store(&waits, true);
    CHECK(thread_create("slow", find_slow, NULL, 16384, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&waiting));
    CHECK(atomic_load(&waiting));
    IS_FILE("/tmp/to folder/inside", "folder/inside");
    FINDS("/dev/mouse", STREAM, -1);
    resolver_remove(resolver_add("meanwhile", open_simple, &disk));
    CHECK(!atomic_load(&slow_ended));
    atomic_store(&waits, false);
    WAIT_SOON(atomic_load(&slow_ended));
    CHECK(atomic_load(&slow_ended));
}

void kernel_main(void)
{
    resolver_init();
    FINDS("/", FOLDER, -1);
    CHECK(lists("/", -1, OK, "bin dev home lib ") && lists("/dev", -1, OK, ""));
    ramdisk_init();
    CHECK(resolver_add("fake", open_fake, fakes) != NULL);
    CHECK(resolver_add("mouse", open_simple, &mouse) != NULL);
    test_module();
    test_how();
    test_own_folders();
    test_files();
    test_cleaning();
    test_links();
    test_names();
    test_mount();
    test_own_links();
    test_counting();
    test_part();
    test_removing();
    test_threads();
    test_waiting();
    test_end();
}

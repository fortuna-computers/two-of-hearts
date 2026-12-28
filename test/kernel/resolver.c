/* The resolver, with tables of the test's own and the files of ramdisk. */
#include "resolver.h"

#include "part.h"
#include "ramdisk.h"
#include "test.h"

#define LONGEST 1023

/* ---- /fake: rows, and a folder for each number, with another changing folder inside ---- */

static atomic_bool waits;   /* the find of /fake/slow waits while it is set */
static atomic_bool waiting; /* and it does */

/* The numbers of threads are put together from both: 12002 is thread 2 of 12. */
static Error find_thread(int item, const char *name, Found *found)
{
    static const Row keys[] = { { "state", .type = ROW_DATABASE }, { 0 } };
    static const Row thread = { .type = ROW_DATABASE, .keys = keys };

    if (strcmp(name, "2") != 0)
        return ERROR_FILE_NOT_FOUND;
    found->what = &thread;
    found->item = item * 1000 + 2;
    return OK;
}

static Error find_fake(int item, const char *name, Found *found)
{
    static const Row keys[] = {
        { "info", .type = ROW_DATABASE },
        { "output", .type = ROW_STREAM },
        { "threads", .type = ROW_DATABASE, .find = find_thread },
        { 0 },
    };
    static const Row number = { .type = ROW_DATABASE, .keys = keys };
    static const Row link = { .type = ROW_LINK }, other = { .type = ROW_BLOCK };

    CHECK(item == 0);
    if (strcmp(name, "12") == 0) {
        found->what = &number;
        found->item = 12;
    } else if (strcmp(name, "player") == 0) {
        found->what = &link;
        strcpy(found->inside, "12");
    } else if (strcmp(name, "to tmp") == 0) {
        found->what = &link;
        strcpy(found->inside, "/tmp/folder");
    } else if (strcmp(name, "broken") == 0) {
        found->what = &other; /* must not be seen */
        return ERROR_NO_ANSWER;
    } else if (strcmp(name, "settings") == 0) { /* there is a row with this name */
        found->what = &other;
    } else if (strcmp(name, "slow") == 0) {
        atomic_store(&waiting, true);
        while (atomic_load(&waits))
            thread_sleep(1);
        found->what = &other;
    } else {
        return ERROR_FILE_NOT_FOUND;
    }
    return OK;
}

static const Row deep_keys[] = { { "value", .type = ROW_BLOCK }, { 0 } };
static const Row fake_keys[] = {
    { "settings", .type = ROW_DATABASE, .keys = deep_keys },
    { "stream", .type = ROW_STREAM },
    { 0 },
};
static const Row fake = { .type = ROW_DATABASE, .keys = fake_keys, .find = find_fake };
static const Row mouse = { .type = ROW_STREAM };
static const Row disk = { .type = ROW_BLOCK };
static const Row empty = { .type = ROW_DATABASE };
static Row tmp = { .type = ROW_VOLUME };

/* ---- Help ---- */

static void check_error(int line, const char *path, Error expected)
{
    Found found;
    char text[160];
    Error e = resolver_find(path, &found);

    if (e == expected && !found.what)
        return;
    snprintf(text, sizeof text, "%.60s: %s, expected: %s\n", path, error_text(e),
             error_text(expected));
    test_print(text);
    test_check(false, __FILE__, line, "the error of resolver_find");
}
#define FAILS(path, error) check_error(__LINE__, path, error)

static void check_found(int line, const char *path, RowType type, int item)
{
    Found found;
    Error e = resolver_find(path, &found);
    char text[160];

    if (e == OK && found.what && found.what->type == type && (item < 0 || found.item == item))
        return;
    snprintf(text, sizeof text, "%.60s: %s, type %d, item %d\n", path, error_text(e),
             e == OK && found.what ? (int)found.what->type : -1, found.item);
    test_print(text);
    test_check(false, __FILE__, line, "what resolver_find gives");
}
#define FINDS(path, type, item) check_found(__LINE__, path, type, item)

/* The path leads to this one of /tmp. */
static void check_file(int line, const char *path, const char *inside)
{
    Found found;
    Error e = resolver_find(path, &found);
    char text[200];

    if (e == OK && found.what == &tmp && strcmp(found.inside, inside) == 0)
        return;
    snprintf(text, sizeof text, "%.60s: %s, inside: %.60s\n", path, error_text(e),
             e == OK ? found.inside : "");
    test_print(text);
    test_check(false, __FILE__, line, "the file that resolver_find gives");
}
#define IS_FILE(path, inside) check_file(__LINE__, path, inside)

static void put_file(const char *path)
{
    File *file;

    CHECK(volume_open(tmp.volume, path, OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_close(file) == OK);
}

static void put_link(const char *path, const char *target)
{
    CHECK(volume_create_link(tmp.volume, path, target) == OK);
}

/* ---- Tests ---- */

static void test_tables(void)
{
    Found found;

    CHECK(resolver_find("/fake", &found) == OK && found.what == &fake && found.item == 0);
    CHECK(resolver_find("/fake/settings", &found) == OK && found.what == &fake_keys[0]);
    CHECK(resolver_find("/fake/settings/value", &found) == OK && found.what == &deep_keys[0]);
    FAILS("/fake/settings/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/fake/settings/value/x", ERROR_FILE_NOT_FOLDER);
    FINDS("/fake/stream", ROW_STREAM, 0);

    FINDS("/fake/12", ROW_DATABASE, 12);
    FINDS("/fake/12/info", ROW_DATABASE, 12);
    FINDS("/fake/12/output", ROW_STREAM, 12);
    FINDS("/fake/12/threads", ROW_DATABASE, 12);
    FINDS("/fake/12/threads/2", ROW_DATABASE, 12002);
    FINDS("/fake/12/threads/2/state", ROW_DATABASE, 12002);
    FAILS("/fake/12/threads/3", ERROR_FILE_NOT_FOUND);
    FAILS("/fake/13", ERROR_FILE_NOT_FOUND);
    FAILS("/fake/13/info", ERROR_FILE_NOT_FOUND);
    FAILS("/fake/12/output/x", ERROR_FILE_NOT_FOLDER);
    FAILS("/fake/broken", ERROR_NO_ANSWER);
    FAILS("/fake/broken/x", ERROR_NO_ANSWER);
    FAILS("/empty/x", ERROR_FILE_NOT_FOUND); /* neither rows nor find */
}

static void test_own_folders(void)
{
    FINDS("/", ROW_DATABASE, 0);
    FINDS("/dev", ROW_DATABASE, -1);
    FINDS("/dev/storage", ROW_DATABASE, -1);
    FINDS("/dev/mouse", ROW_STREAM, 0);
    FINDS("/dev/storage/disk", ROW_BLOCK, 0);
    FAILS("/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/storage/nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/storage", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/dev", ERROR_FILE_NOT_FOUND);
    FAILS("/dev/mouse/x", ERROR_FILE_NOT_FOLDER);
    FAILS("/DEV", ERROR_FILE_NOT_FOUND);
    FAILS("/de", ERROR_FILE_NOT_FOUND);
    FAILS("/devi", ERROR_FILE_NOT_FOUND);
}

static void test_files(void)
{
    CHECK(volume_create_folder(tmp.volume, "folder") == OK);
    CHECK(volume_create_folder(tmp.volume, "folder/deeper") == OK);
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
    char path[LONGEST + 10];

    IS_FILE("//tmp///folder/./deeper/", "folder/deeper");
    IS_FILE("/tmp/", "");
    IS_FILE("/tmp/.", "");
    IS_FILE("/tmp/x/../file", "file"); /* x doesn't exist */
    IS_FILE("/tmp/folder/deeper/../../file", "file");
    IS_FILE("/../tmp", "");
    IS_FILE("/dev/../../../tmp/file", "file");
    FAILS("/tmp/...", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/..file", ERROR_FILE_NOT_FOUND);
    FINDS("/..", ROW_DATABASE, 0);
    FINDS("/tmp/..", ROW_DATABASE, 0);
    FINDS("///", ROW_DATABASE, 0);
    FAILS("", ERROR_FILE_BAD_NAME);
    FAILS("tmp", ERROR_FILE_BAD_NAME);
    FAILS("./tmp", ERROR_FILE_BAD_NAME);

    fill_path(path, LONGEST);
    FAILS(path, ERROR_FILE_NOT_FOUND);
    fill_path(path, LONGEST + 1);
    FAILS(path, ERROR_FILE_BAD_NAME);
    memset(path, '/', LONGEST + 1); /* what is cleaned away doesn't count */
    strcpy(path + LONGEST + 1, "tmp");
    IS_FILE(path, "");
}

static void test_links(void)
{
    char target[LONGEST + 1], path[40];

    put_link("last", "file");
    put_link("to folder", "folder");
    put_link("folder/up", "../file");
    put_link("folder/full", "/tmp/folder/deeper");
    put_link("folder/far", "../../tmp/./folder//deeper/");
    put_link("to fake", "/fake/12/threads");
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
    FINDS("/tmp/to fake", ROW_DATABASE, 12);
    FINDS("/tmp/to fake/2/state", ROW_DATABASE, 12002);
    FINDS("/tmp/to root", ROW_DATABASE, 0);
    IS_FILE("/tmp/to root/tmp/to folder/inside", "folder/inside");
    FAILS("/tmp/to nothing", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/to nothing/x", ERROR_FILE_NOT_FOUND);
    FAILS("/tmp/to itself", ERROR_FILE_TOO_MANY_LINKS);
    FAILS("/tmp/circle a", ERROR_FILE_TOO_MANY_LINKS);

    /* Those that find gives. */
    FINDS("/fake/player", ROW_DATABASE, 12);
    FINDS("/fake/player/output", ROW_STREAM, 12);
    IS_FILE("/fake/to tmp", "folder");
    IS_FILE("/fake/to tmp/full/deepest", "folder/deeper/deepest");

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

static bool part_lists(const char *expected)
{
    char text[200] = "";
    PartValue list;
    ValueData data[2];

    CHECK(part_value_find(part_find("resolver"), "paths", &list));
    for (unsigned i = 0; part_value_item(&list, i, data, 2) == ITEM_OK; i++) {
        char type[VALUE_TEXT_SIZE];

        value_to_text(&list.row->item[1], &data[1], type, sizeof type);
        size_t used = strlen(text);
        snprintf(text + used, sizeof text - used, "%s %s, ", data[0].text, type);
    }
    if (strcmp(text, expected) == 0)
        return true;
    test_print(text);
    return false;
}

static void test_adding(void)
{
    CHECK(part_lists("/tmp files, /fake database, /dev/mouse stream, /dev/storage/disk block, "
                     "/empty database, "));
    resolver_remove("/dev/mouse");
    FAILS("/dev/mouse", ERROR_FILE_NOT_FOUND);
    FINDS("/dev", ROW_DATABASE, -1);
    resolver_remove("/dev/storage/disk");
    FAILS("/dev/storage/disk", ERROR_FILE_NOT_FOUND);
    FINDS("/dev/storage", ROW_DATABASE, -1); /* the folders stay */
    CHECK(part_lists("/tmp files, /fake database, /empty database, "));

    resolver_add("/dev/storage/disk", &mouse); /* the same path, with something else */
    resolver_add("/dev/mouse", &mouse);
    FINDS("/dev/storage/disk", ROW_STREAM, 0);
    CHECK(part_lists("/tmp files, /fake database, /empty database, /dev/storage/disk stream, "
                     "/dev/mouse stream, "));
    resolver_remove("/dev/storage/disk");
    resolver_add("/dev/storage", &disk); /* where a folder was left */
    FINDS("/dev/storage", ROW_BLOCK, 0);
    resolver_remove("/dev/storage");
    resolver_add("/dev/storage/disk", &disk);
    FINDS("/dev/storage/disk", ROW_BLOCK, 0);

    for (int i = 0; i < 200; i++) { /* the places are used again */
        resolver_add("/again", &empty);
        resolver_remove("/again");
    }
}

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

static void test_action(void)
{
    CHECK(answers("/tmp", OK, "/tmp: files of /tmp"));
    CHECK(answers("/tmp/to folder/inside", OK,
                  "/tmp/to folder/inside: files of /tmp, folder/inside"));
    CHECK(answers("/dev", OK, "/dev: database"));
    CHECK(answers("/dev/mouse", OK, "/dev/mouse: stream"));
    CHECK(answers("/fake/12/info", OK, "/fake/12/info: database, item 12"));
    CHECK(answers("/nothing", ERROR_FILE_NOT_FOUND, ""));
    CHECK(answers("tmp", ERROR_FILE_BAD_NAME, ""));
}

/* ---- Several threads ---- */

static atomic_bool stop_finding;
static atomic_int finders, found_count;

static void keep_finding(void *arg)
{
    const Row *what = arg;
    Found found;

    while (!atomic_load(&stop_finding)) {
        Error e = resolver_find("/dev/comes/and goes", &found);

        CHECK(e == OK ? found.what == what : e == ERROR_FILE_NOT_FOUND && !found.what);
        atomic_fetch_add(&found_count, e == OK);
        CHECK(resolver_find("/tmp/to folder/full/deepest", &found) == OK && found.what == &tmp);
        thread_sleep(0);
    }
    atomic_fetch_sub(&finders, 1);
}

static void test_threads(void)
{
    atomic_store(&finders, 2);
    for (int i = 0; i < 2; i++)
        CHECK(thread_create("finder", keep_finding, (void *)&disk, 8192, PRIORITY_NORMAL));
    for (int i = 0; i < 300; i++) {
        resolver_add("/dev/comes/and goes", &disk);
        if (i % 10 == 0)
            thread_sleep(1);
        resolver_remove("/dev/comes/and goes");
        if (i % 10 == 5)
            thread_sleep(1);
    }
    resolver_add("/dev/comes/and goes", &disk);
    int before = atomic_load(&found_count);
    WAIT_SOON(atomic_load(&found_count) > before);
    CHECK(atomic_load(&found_count) > before);
    atomic_store(&stop_finding, true);
    WAIT_SOON(atomic_load(&finders) == 0);
    CHECK(atomic_load(&finders) == 0);
    resolver_remove("/dev/comes/and goes");
}

static atomic_bool slow_ended;

static void find_slow(void *arg)
{
    (void)arg;
    FINDS("/fake/slow", ROW_BLOCK, 0);
    atomic_store(&slow_ended, true);
}

static void test_waiting(void)
{
    atomic_store(&waits, true);
    CHECK(thread_create("slow", find_slow, NULL, 8192, PRIORITY_NORMAL));
    WAIT_SOON(atomic_load(&waiting));
    CHECK(atomic_load(&waiting));
    IS_FILE("/tmp/to folder/inside", "folder/inside");
    FINDS("/fake/12", ROW_DATABASE, 12);
    resolver_add("/meanwhile", &disk);
    resolver_remove("/meanwhile");
    CHECK(!atomic_load(&slow_ended));
    atomic_store(&waits, false);
    WAIT_SOON(atomic_load(&slow_ended));
    CHECK(atomic_load(&slow_ended));
}

void kernel_main(void)
{
    resolver_init();
    ramdisk_init();
    tmp.volume = ramdisk_volume();
    FINDS("/", ROW_DATABASE, 0);
    resolver_add("/tmp", &tmp);
    resolver_add("/fake", &fake);
    resolver_add("/dev/mouse", &mouse);
    resolver_add("/dev/storage/disk", &disk);
    resolver_add("/empty", &empty);
    test_tables();
    test_own_folders();
    test_files();
    test_cleaning();
    test_links();
    test_adding();
    test_action();
    test_threads();
    test_waiting();
    test_end();
}

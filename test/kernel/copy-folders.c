/* Copies and moves of whole folders, between /tmp and cards in memory. */
#include "card-files.h"
#include "copy-places.h"
#include "ipc.h"
#include "ramdisk.h"
#include "resolver/db-key.h"

#define PATH 1024
#ifdef __SANITIZE_THREAD__
#define FILES 100 /* each is many times slower */
#else
#define FILES 1000
#endif

/* ---- Trees ---- */

static const char *in(const char *folder, const char *name)
{
    static char paths[4][PATH];
    static unsigned count;
    char *path = paths[count++ % 4];

    snprintf(path, PATH, "%s/%s", folder, name);
    return path;
}

static void make_folder(const char *path)
{
    char folder[PATH];

    strcpy(folder, path);
    char *slash = strrchr(folder, '/');
    *slash = '\0';
    make(folder, slash + 1, "folder", NULL);
}

/* The first name in it, as a key. False: it isn't a folder, or is empty. */
static bool get_first(const char *path, char *key, size_t size)
{
    static char name[NAME_SIZE];
    char folder[PATH], field[NAME_SIZE], type[16] = "";
    DbValue value = { 0 };
    Keys *keys;

    strcpy(folder, path);
    char *slash = strrchr(folder, '/');
    *slash = '\0';
    snprintf(field, sizeof field, "%s/type", slash + 1);
    Database *db = open_folder(folder);
    CHECK(db_get_text(db, field, type, sizeof type, NULL) == OK && db_close(db) == OK);
    if (strcmp(type, "folder") != 0)
        return false;
    db = open_folder(path);
    CHECK(db_keys_start(db, "", &keys) == OK);
    Error e = db_keys_next(keys, name, sizeof name, &value);
    db_keys_end(keys);
    CHECK(db_close(db) == OK && (e == OK || e == ERROR_KEYS_END));
    return e == OK && db_key_write(name, key, size) <= size;
}

/* Down to what has nothing in it, which goes, and up again. No name of a folder may have a "~". */
static void remove_tree(const char *folder, const char *name)
{
    static char path[PATH];
    size_t top = strlen(folder) + 1 + strlen(name);

    snprintf(path, sizeof path, "%s/%s", folder, name);
    for (;;) {
        size_t length = strlen(path);

        if (!strchr(path + top, '~') &&
            get_first(path, path + length + 1, sizeof path - length - 1)) {
            path[length] = '/';
            continue;
        }
        char *slash = strrchr(path, '/');
        *slash = '\0';
        remove_name(path, slash + 1);
        if (length == top || is_there(path, slash + 1)) /* it failed, and would again */
            return;
    }
}

/* Three levels, with an empty folder, links and marks. */
static void make_tree(const char *root)
{
    char path[40];

    snprintf(path, sizeof path, "%s", root); /* in() uses its memory again */
    make_folder(path);
    make_file(in(path, "one"), 1000, 1);
    make_folder(in(path, "empty"));
    make_folder(in(path, "sub"));
    make_file(in(path, "sub/program"), 100000, 2);
    make(in(path, "sub"), "link", "link", "../one");
    make(in(path, "sub"), "nowhere", "link", "/sd/none");
    make_folder(in(path, "sub/deep"));
    make_file(in(path, "sub/deep/nothing"), 0, 3);
    make_file(in(path, "sub/deep/~name"), 10, 4);
    mark(in(path, "sub/deep"), "nothing", false, false);
    mark(in(path, "sub/deep"), "~0name", true, true);
    mark(in(path, "sub"), "program", true, false);
    mark(in(path, "sub"), "link", false, false);
    mark(in(path, "sub"), "nowhere", false, true);
    mark(in(path, "sub"), "deep", false, true);
    mark(path, "one", false, true);
    mark(path, "empty", false, false);
    mark(path, "sub", false, true);
}
#define TREE_BYTES 101010

static bool is_tree(const char *root, bool same_dates)
{
    char path[40];

    snprintf(path, sizeof path, "%s", root);
    return file_is(in(path, "one"), 1000, 1) && file_is(in(path, "sub/program"), 100000, 2) &&
           file_is(in(path, "sub/deep/nothing"), 0, 0) &&
           file_is(in(path, "sub/deep/~name"), 10, 4) && file_is(in(path, "sub/link"), 1000, 1) &&
           leads_to(in(path, "sub"), "link", "../one") &&
           leads_to(in(path, "sub"), "nowhere", "/sd/none") &&
           has_marks(in(path, "sub/deep"), "nothing", false, false, same_dates) &&
           has_marks(in(path, "sub/deep"), "~0name", true, true, same_dates) &&
           has_marks(in(path, "sub"), "program", true, false, same_dates) &&
           has_marks(in(path, "sub"), "link", false, false, same_dates) &&
           has_marks(in(path, "sub"), "nowhere", false, true, same_dates) &&
           has_marks(in(path, "sub"), "deep", false, true, same_dates) &&
           has_marks(path, "one", false, true, same_dates) &&
           has_marks(path, "empty", false, false, same_dates) &&
           has_marks(path, "sub", false, true, same_dates);
}

/* ---- Something that happens during a copy to a card ---- */

static void (*meanwhile)(void);      /* only touches /tmp. Called once */
static CopyProgress *watched;        /* when it is so far */
static bool at_the_end;              /* the copy has its name; or else something was copied */
static Error (*write_card)(Device *, uint64_t, uint32_t, const void *);

static void look_at_progress(void)
{
    void (*now)(void) = meanwhile;

    if (!now || (at_the_end ? atomic_load(&watched->state) != COPY_FINISHING
                            : atomic_load(&watched->done) == 0))
        return;
    meanwhile = NULL;
    now();
}

static Error write_and_look(Device *d, uint64_t sector, uint32_t count, const void *from)
{
    look_at_progress();
    return write_card(d, sector, count, from);
}

static Error flush_and_look(Device *d)
{
    (void)d;
    look_at_progress();
    return OK;
}

/* ---- Tests ---- */

static const char *const places[] = { "/tmp", "/sd", "/sd2" };

/* Every pair of places, and within each. */
static void test_places(void)
{
    char from[20], to[20];

    for (int pair = 0; pair < 9; pair++) {
        const char *one = places[pair / 3], *other = places[pair % 3];
        CopyProgress progress = COPY_PROGRESS_START;

        snprintf(from, sizeof from, "%s/a", one);
        snprintf(to, sizeof to, "%s/b", other);
        make_tree(from);
        mark(one, "a", false, true);
        CHECK(files_copy(from, to, false, &progress) == OK);
        CHECK(progress.done == TREE_BYTES && progress.total == TREE_BYTES &&
              progress.state == COPY_FINISHING);
        CHECK(is_tree(from, true) && is_tree(to, false));
        CHECK(has_marks(one, "a", false, true, true) && has_marks(other, "b", false, true, false));
        remove_tree(other, "b");

        progress = (CopyProgress)COPY_PROGRESS_START;
        CHECK(files_move(from, to, false, &progress) == OK);
        CHECK(progress.state == (one == other ? COPY_PREPARING : COPY_FINISHING));
        CHECK(one == other || (progress.done == TREE_BYTES && progress.total == TREE_BYTES));
        CHECK(is_tree(to, true) && has_marks(other, "b", false, true, true) && !is_there(one, "a"));
        remove_tree(other, "b");

        progress = (CopyProgress)COPY_PROGRESS_START; /* an empty one, with a "/" at the end */
        make_folder(from);
        CHECK(files_copy(in(from, ""), in(to, ""), false, &progress) == OK && progress.total == 0);
        CHECK(files_move(in(from, ""), in(to, ""), true, NULL) == OK && !is_there(one, "a"));
        remove_name(other, "b");
    }
    CHECK(all_clean());
}

static void test_many_files(void)
{
    CopyProgress progress = COPY_PROGRESS_START;
    char path[40];
    int right = 0;

    make_folder("/tmp/many");
    for (int i = 0; i < FILES; i++) {
        snprintf(path, sizeof path, "/tmp/many/%d", i);
        make_file(path, 10, i);
    }
    CHECK(files_move("/tmp/many", "/sd/many", false, &progress) == OK && progress.done == 10 * FILES);
    CHECK(!is_there("/tmp", "many"));
    for (int i = 0; i < FILES; i++) {
        snprintf(path, sizeof path, "/sd/many/%d", i);
        right += file_is(path, 10, i);
    }
    CHECK(right == FILES);
    CHECK(files_move("/sd/many", "/tmp/many", false, NULL) == OK && !is_there("/sd", "many"));
    for (int i = 0; i < FILES; i++) { /* remove_tree would list them all, each time */
        snprintf(path, sizeof path, "%d", i);
        remove_name("/tmp/many", path);
    }
    remove_name("/tmp", "many");
}

/* 64 folders inside each other, and one more. */
static void test_levels(void)
{
    static char path[PATH];

    strcpy(path, "/tmp/d");
    make_folder(path);
    for (int i = 1; i < 64; i++) {
        strcat(path, "/d");
        make_folder(path);
    }
    make_file(in(path, "file"), 10, 1);
    CHECK(files_copy("/tmp/d", "/sd/d", false, NULL) == OK);
    strcpy(path, "/sd");
    for (int i = 0; i < 64; i++)
        strcat(path, "/d");
    CHECK(file_is(in(path, "file"), 10, 1));
    strcat(path, "/d");
    make_folder(path);
    CHECK(files_copy("/sd/d", "/tmp/x", false, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_move("/sd/d", "/tmp/x", false, NULL) == ERROR_BAD_REQUEST);
    CHECK(!is_there("/tmp", "x") && all_clean());
    remove_tree("/tmp", "d");
    remove_tree("/sd", "d");
}

/* The copy's path is longer than the original's. */
static void test_long_path(void)
{
    static char path[PATH];

    strcpy(path, "/tmp/l");
    make_folder(path);
    while (strlen(path) + 101 < 1000) {
        size_t length = strlen(path);

        path[length] = '/';
        memset(path + length + 1, 'n', 100);
        path[length + 101] = '\0';
        make_folder(path);
    }
    make_file("/tmp/l/first", 10, 1);
    CHECK(files_copy("/tmp/l", "/sd/a name of more than a hundred bytes, so that what is inside the "
                               "copy has a path that no longer fits in what a path can be", false,
                     NULL) == ERROR_FILE_BAD_NAME);
    CHECK(all_clean());
    remove_tree("/tmp", "l");
}

static void test_into_itself(void)
{
    static const struct {
        const char *from, *to;
    } bad[] = {
        { "/tmp/a", "/tmp/a/x" },     { "/tmp/a", "/tmp/a/sub/deep/x" },
        { "/tmp/a", "/tmp/inside/x" }, { "/sd/a", "/sd/a/x" },
        { "/sd/a", "/sd/A/SUB/x" },   { "/sd/a", "/tmp/card/Sub/x" },
        { "/sd/A", "/sd/a/sub/x" },
    };

    make_tree("/tmp/a");
    make_tree("/sd/a");
    make("/tmp", "inside", "link", "a/sub");
    make("/tmp", "card", "link", "/sd/a");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(files_copy(bad[i].from, bad[i].to, false, NULL) == ERROR_BAD_REQUEST);
        CHECK(files_move(bad[i].from, bad[i].to, false, NULL) == ERROR_BAD_REQUEST);
    }
    CHECK(files_copy("/tmp/a", "/tmp/a", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_move("/tmp/a", "/tmp/a", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_copy("/sd/a", "/sd/A", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_copy("/tmp/card", "/sd/a", true, NULL) == ERROR_BAD_REQUEST);
    CHECK(files_move("/sd/a", "/sd/A", false, NULL) == OK);
    CHECK(is_tree("/tmp/a", true) && is_tree("/sd/a", true) && all_clean());

    /* The path is a link: a copy follows it, and a move moves it. */
    CHECK(files_copy("/tmp/card", "/tmp/b", false, NULL) == OK && is_tree("/tmp/b", false));
    CHECK(files_move("/tmp/card", "/sd2/card", false, NULL) == OK);
    CHECK(leads_to("/sd2", "card", "/sd/a") && is_tree("/sd/a", true));
    remove_name("/sd2", "card");
    remove_name("/tmp", "inside");
    remove_tree("/tmp", "a");
    remove_tree("/tmp", "b");
    remove_tree("/sd", "a");
}

static void test_replace(void)
{
    static const struct {
        const char *name;
        Error error; /* with replace */
    } there[] = {
        { "file", ERROR_FILE_NOT_FOLDER }, { "link", ERROR_FILE_NOT_FOLDER },
        { "full", ERROR_FILE_NOT_EMPTY },  { "marked", ERROR_FILE_READ_ONLY },
    };

    make_tree("/tmp/a");
    for (int place = 0; place < 2; place++) {
        const char *folder = place ? "/sd" : "/tmp";

        make_file(in(folder, "file"), 10, 1);
        make(folder, "link", "link", "empty");
        make_folder(in(folder, "full"));
        make_file(in(folder, "full/x"), 10, 2);
        make_folder(in(folder, "marked"));
        mark(folder, "marked", false, true);
        make_folder(in(folder, "empty"));
        for (size_t i = 0; i < sizeof there / sizeof there[0]; i++) {
            const char *to = in(folder, there[i].name);
            CopyProgress progress = COPY_PROGRESS_START;

            CHECK(files_copy("/tmp/a", to, false, &progress) == ERROR_FILE_EXISTS);
            CHECK(files_move("/tmp/a", to, false, &progress) == ERROR_FILE_EXISTS);
            CHECK(files_copy("/tmp/a", to, true, &progress) == there[i].error);
            CHECK(files_move("/tmp/a", to, true, &progress) == there[i].error);
            CHECK(progress.total == -1); /* before the count */
        }
        CHECK(files_copy("/tmp/a", in(folder, "empty"), false, NULL) == ERROR_FILE_EXISTS);
        CHECK(files_copy("/tmp/a", in(folder, "empty"), true, NULL) == OK);
        CHECK(is_tree(in(folder, "empty"), false));
        remove_tree(folder, "empty");
        make_folder(in(folder, "empty"));
        CHECK(files_move("/tmp/a", in(folder, "empty"), true, NULL) == OK);
        CHECK(is_tree(in(folder, "empty"), true) && !is_there("/tmp", "a"));
        CHECK(files_move(in(folder, "empty"), "/tmp/a", false, NULL) == OK);
        remove_name(folder, "file");
        remove_name(folder, "link");
        remove_name(folder, "marked");
        remove_tree(folder, "full");
    }
    CHECK(is_tree("/tmp/a", true) && all_clean());
    remove_tree("/tmp", "a");
}

/* What only one of the places can have. */
static void test_other_things(void)
{
    CopyProgress progress = COPY_PROGRESS_START;

    make_folder("/shared/a");
    make("/shared/a", "stream", "stream", NULL);
    CHECK(files_copy("/shared/a", "/tmp/x", false, &progress) == ERROR_WRONG_TYPE);
    CHECK(files_move("/shared/a", "/tmp/x", false, &progress) == ERROR_WRONG_TYPE);
    CHECK(progress.state == COPY_PREPARING && is_there("/shared/a", "stream"));
    Database *shared = open_folder("/shared/a"); /* what is there has no mark read_only */
    CHECK(db_remove(shared, "stream") == OK && db_close(shared) == OK);
    shared = open_folder("/shared");
    CHECK(db_remove(shared, "a") == OK && db_close(shared) == OK);
    make_folder("/tmp/a");
    make_file("/tmp/a/Name", 10, 1);
    make_file("/tmp/a/name", 10, 2);
    CHECK(files_copy("/tmp/a", "/sd/a", false, NULL) == ERROR_FILE_EXISTS);
    make_file("/tmp/a/what?", 10, 2);
    CHECK(files_move("/tmp/a", "/sd/a", false, NULL) == ERROR_FILE_EXISTS);
    remove_name("/tmp/a", "name");
    CHECK(files_move("/tmp/a", "/sd/a", false, NULL) == ERROR_FILE_BAD_NAME);
    CHECK(file_is("/tmp/a/Name", 10, 1) && !is_there("/sd", "a") && all_clean());
    CHECK(!is_there("/tmp", "x"));
    remove_tree("/tmp", "a");
}

/* ---- During a copy ---- */

static Block *writing;

static void change_what_is_left(void)
{
    remove_name("/tmp/a", "gone");
    make_file("/tmp/a/sub/new", 5000, 6);
    CHECK(block_write(writing, AT_END, "more", 4, NULL) == OK);
}

static void test_changes_meanwhile(void)
{
    for (int moves = 0; moves < 2; moves++) {
        Work w = { .from = "/tmp/a", .to = "/sd/a", .moves = moves };
        uint64_t size;

        make_folder("/tmp/a");
        make_file("/tmp/a/first", 200000, 1);
        make_file("/tmp/a/gone", 1000, 2);
        make_file("/tmp/a/written", 1000, 3);
        make_folder("/tmp/a/sub");
        CHECK(block_open("/tmp/a/written", OPEN_WRITE, &writing) == OK);
        watched = &w.progress;
        at_the_end = false;
        w.progress = (CopyProgress)COPY_PROGRESS_START;
        meanwhile = change_what_is_left;
        start_work(&w);
        CHECK(end_of(&w) == OK && !meanwhile);
        CHECK(w.progress.done == 206004 && w.progress.total == 206004);
        CHECK(file_is("/sd/a/first", 200000, 1) && file_is("/sd/a/sub/new", 5000, 6));
        CHECK(!is_there("/sd/a", "gone") && is_there("/tmp", "a") == !moves);
        CHECK(block_size(writing, &size) == OK && size == 1004); /* its own, also without a name */
        CHECK(block_close(writing) == OK && block_open("/sd/a/written", OPEN_READ, &writing) == OK);
        CHECK(block_size(writing, &size) == OK && size == 1004 && block_close(writing) == OK);
        remove_tree("/sd", "a");
        if (!moves)
            remove_tree("/tmp", "a");
    }
    CHECK(all_clean());
}

static void add_to_original(void)
{
    make_file("/tmp/a/sub/deep/new", 10, 7);
    remove_name("/tmp/a", "one");
}

/* It stays, with the folders that it is in and their marks. */
static void test_new_after_copy(void)
{
    CopyProgress progress = COPY_PROGRESS_START;

    make_tree("/tmp/a");
    mark("/tmp", "a", false, true);
    watched = &progress;
    at_the_end = true;
    meanwhile = add_to_original;
    CHECK(files_move("/tmp/a", "/sd/a", false, &progress) == ERROR_FILE_NOT_EMPTY && !meanwhile);
    CHECK(is_tree("/sd/a", true) && !is_there("/sd/a/sub/deep", "new"));
    CHECK(file_is("/tmp/a/sub/deep/new", 10, 7));
    CHECK(!is_there("/tmp/a", "empty") && !is_there("/tmp/a/sub", "program") &&
          !is_there("/tmp/a/sub", "nowhere") && !is_there("/tmp/a/sub/deep", "~0name"));
    /* In /tmp a folder keeps its date when what is in it changes. */
    CHECK(has_marks("/tmp", "a", false, true, true) && has_marks("/tmp/a", "sub", false, true, true) &&
          has_marks("/tmp/a/sub", "deep", false, true, true));
    remove_tree("/tmp", "a");
    remove_tree("/sd", "a");
    CHECK(all_clean());
}

static void test_no_space(void)
{
    make_tree("/tmp/a");
    make_file("/tmp/a/large", MB, 5);
    make_file("/sd2/fill", 2 * MB, 1);
    CHECK(files_copy("/tmp/a", "/sd2/a", false, NULL) == ERROR_FILE_NO_SPACE);
    CHECK(files_move("/tmp/a", "/sd2/a", false, NULL) == ERROR_FILE_NO_SPACE);
    CHECK(is_tree("/tmp/a", true) && file_is("/tmp/a/large", MB, 5));
    CHECK(!is_there("/sd2", "a") && all_clean());
    remove_name("/sd2", "fill");
    remove_tree("/tmp", "a");
}

/* The card of `from` goes away in the middle, and then that of `to`. */
static void test_card_out(void)
{
    Work w = { .from = "/sd/a", .moves = true };

    make_tree("/sd/a");
    make_file("/sd/a/large", MB / 2, 5);
    for (int i = 0; i < 2; i++) {
        w.to = i ? "/sd2/a" : "/tmp/a";
        atomic_store(&cards[0].slow, true);
        start_work(&w);
        WAIT_SOON(atomic_load(&w.progress.done) > 0);
        take_out(&cards[i]);
        CHECK(end_of(&w) == ERROR_GONE);
        atomic_store(&cards[0].slow, false);
        put_in(&cards[i]);
        wait_for(i ? "/sd2" : "/sd");
        CHECK(!is_there(i ? "/sd2" : "/tmp", "a"));
        CHECK(is_tree("/sd/a", true) && file_is("/sd/a/large", MB / 2, 5));
    }
    CHECK(is_clean("/tmp"));
    if (is_there("/sd2", "a.copying")) /* it couldn't be removed */
        remove_tree("/sd2", "a.copying");
    remove_tree("/sd", "a");
}

/* At 20 moments, the end too. */
static void test_cancel(void)
{
    Work w = { .from = "/sd/a", .to = "/sd2/a", .moves = true };
    unsigned cancelled = 0;

    make_tree("/sd/a");
    make_file("/sd/a/large", MB / 4, 5);
    w.progress = (CopyProgress)COPY_PROGRESS_START; /* before it begins */
    CHECK(copy_cancel(&w.progress));
    CHECK(files_copy(w.from, w.to, false, &w.progress) == ERROR_CANCELLED);
    CHECK(files_move(w.from, w.to, false, &w.progress) == ERROR_CANCELLED);
    for (int i = 0; i < 20; i++) {
        start_work(&w);
        WAIT_SOON(atomic_load(&w.progress.done) >= (TREE_BYTES + MB / 4) / 19 * i ||
                  atomic_load(&w.result) != -1);
        bool in_time = copy_cancel(&w.progress);
        CHECK(end_of(&w) == (in_time ? ERROR_CANCELLED : OK));
        CHECK(is_tree(in_time ? w.from : w.to, true));
        CHECK(!is_there(in_time ? "/sd2" : "/sd", "a") && all_clean());
        cancelled += in_time;
        if (!in_time)
            CHECK(files_move(w.to, w.from, false, NULL) == OK);
    }
    CHECK(cancelled > 0);
    remove_tree("/sd", "a");
}

static void test_whole_card(void)
{
    CopyProgress progress = COPY_PROGRESS_START;

    make_tree("/sd/a");
    make_file("/sd/b", 100, 5);
    CHECK(files_move("/sd", "/sd2/backup", false, &progress) == ERROR_FILE_READ_ONLY);
    CHECK(progress.state == COPY_PREPARING && progress.total == -1);
    CHECK(files_copy("/sd", "/sd2/backup", false, &progress) == OK);
    CHECK(progress.done == TREE_BYTES + 100 && progress.total == progress.done);
    CHECK(is_tree("/sd2/backup/a", false) && file_is("/sd2/backup/b", 100, 5));
    CHECK(has_marks("/sd2", "backup", false, false, false) && all_clean());
    CHECK(files_copy("/sd/", "/sd/backup", false, NULL) == ERROR_BAD_REQUEST);
    remove_tree("/sd2", "backup");
    remove_tree("/sd", "a");
    remove_name("/sd", "b");
}

void kernel_main(void)
{
    write_card = driver.write;
    driver.write = write_and_look;
    driver.flush = flush_and_look;
    make_card(&cards[0], 5000, 2);
    make_card(&cards[1], 5000, 2);
    resolver_init();
    fs_init();
    ramdisk_init();
    ipc_init();
    drivers_start(drivers);
    fs_start();
    for (int i = 0; i < 2; i++) {
        put_in(&cards[i]);
        wait_for(i ? "/sd2" : "/sd");
    }

    size_t free_before = mem_free_size();
    test_places();
    test_many_files();
    test_levels();
    test_long_path();
    test_into_itself();
    test_replace();
    test_other_things();
    test_changes_meanwhile();
    test_new_after_copy();
    test_no_space();
    test_card_out();
    test_cancel();
    test_whole_card();
    thread_sleep(100);
    /* The Nano gives back the stacks of the last threads only when others come. */
    CHECK(mem_free_size() + 5 * STACK > free_before);
    drivers_stop();
    test_end();
}

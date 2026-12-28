/* The module fs with a tree that isn't on a card: the one of ramdisk, below fs. */
#include "fs.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "resolver.h"
#include "card-files.h"
#include "folder-tests.h"

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

#define DATE INT64_C(1500000000123457) /* an odd number: no card could keep it */

static FileTree *sd, *below;
static atomic_int sd_mounted, sd_unmounted, others_mounted, others_unmounted;

static void mounted_event(const char *name)
{
    FileTree *v = card_files(name);

    if (!sd) /* the first one, inside fs_start */
        sd = v;
    atomic_fetch_add(v == sd ? &sd_mounted : &others_mounted, 1);
}

static void unmounted_event(const char *name)
{
    FileTree *v = card_files(name);

    atomic_fetch_add(v == sd ? &sd_unmounted : &others_unmounted, 1);
}

static MountEvents mount_events = { mounted_event, unmounted_event };

static bool is_named(FileTree *v, const char *name)
{
    return strcmp(card_name(v), name) == 0;
}

static int64_t date_of(FileTree *v, const char *path)
{
    FileInfo info = { 0 };

    CHECK(tree_file_info(v, path, &info) == OK);
    return info.changed;
}

/* The date of the only file in this folder, as a list gives it. */
static int64_t listed_date(const char *folder)
{
    static char name[NAME_SIZE];
    FileInfo info = { 0 };
    Folder *list;

    CHECK(tree_open_folder(sd, folder, &list) == OK);
    CHECK(folder_next(list, name, &info) == OK && name[0]);
    folder_close(list);
    return info.changed;
}

/* As when a file of the PC's folder is edited on the PC. */
static void change_date_below(const char *path, int64_t date)
{
    CHECK(tree_change(below, path, &(FileChanges){ .set_changed = true, .changed = date }) == OK);
}

static Error act(const char *action, const char *name)
{
    Part *part = part_find("fs");
    char answer[100];

    return part_action_run(part, part_action_find(part, action), &name, 1, answer, sizeof answer);
}

static void test_start(void)
{
    CHECK(card_next(NULL) == sd && sd != NULL && sd != below && card_next(sd) == NULL);
    CHECK(is_named(sd, "sd") && atomic_load(&sd_mounted) == 1);
    CHECK(tree_look(below, ".removed/7") == ERROR_FILE_NOT_FOUND); /* it was there before */
    CHECK(tree_look(sd, ".removed") == ERROR_FILE_NOT_FOUND);
}

static void test_shared(void)
{
    tree_test_opening(sd);
    tree_test_writing(sd);
    tree_test_replacing(sd);
    tree_test_names(sd);
    tree_test_changes(sd);
    tree_test_open_files(sd);
    tree_test_appends(sd);
    resource_test_name(sd);
    folder_test_database(sd, "/sd/db");
}

static void test_dates(void)
{
    FileInfo info;
    File *file;

    CHECK(tree_create_folder(sd, "dates") == OK);
    tree_put(sd, "dates/file", "text");
    change_date_below("dates/file", DATE);
    CHECK(date_of(sd, "dates/file") == DATE && listed_date("dates") == DATE);

    CHECK(tree_open(sd, "dates/file", OPEN_WRITE, &file) == OK);
    tree_append(file, " more");
    change_date_below("dates/file", DATE + 2);
    CHECK(file_info(file, &info) == OK && info.changed == DATE + 2);
    CHECK(date_of(sd, "dates/file") == DATE + 2 && listed_date("dates") == DATE + 2);
    CHECK(file_close(file) == OK);
    CHECK(date_of(sd, "dates/file") == DATE + 2 && listed_date("dates") == DATE + 2);

    CHECK(tree_rename(sd, "dates/file", "dates/renamed") == OK);
    CHECK(date_of(sd, "dates/renamed") == DATE + 2);
    change_date_below("dates", DATE);
    CHECK(date_of(sd, "dates") == DATE);
}

/* While a file is removed but still open, REMOVED_FOLDER is there, and nobody sees it. */
static void test_removed(void)
{
    uint64_t size;
    File *file;

    tree_put(sd, "removed", "text");
    unsigned count = tree_count(sd, "", "removed", &size);
    CHECK(tree_open(sd, "removed", OPEN_READ, &file) == OK && tree_remove(sd, "removed") == OK);
    CHECK(tree_is(below, ".removed", FILE_FOLDER));
    CHECK(tree_look(sd, ".removed") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_count(sd, "", ".removed", &size) == count - 1 && size == UINT64_MAX);
    CHECK(tree_reads(file, "text") && file_close(file) == OK);
}

static void test_unmounting(void)
{
    int mounted = atomic_load(&sd_mounted), unmounted = atomic_load(&sd_unmounted);
    File *file;

    tree_put(sd, "kept", "text");
    CHECK(tree_open(sd, "kept", OPEN_READ, &file) == OK);
    CHECK(card_unmount(sd) == ERROR_FILE_OPEN && tree_reads(file, "text"));
    CHECK(file_close(file) == OK && card_unmount(sd) == OK);
    WAIT_FOR(atomic_load(&sd_unmounted) == unmounted + 1);
    CHECK(tree_look(sd, "kept") == ERROR_GONE && card_next(NULL) == NULL);
    CHECK(card_unmount(sd) == ERROR_GONE);
    CHECK(tree_has(below, "kept", "text"));

    /* What is left in REMOVED_FOLDER goes at the next mount. */
    tree_put(below, ".removed/8", "left");
    CHECK(card_mount(sd) == OK && tree_has(sd, "kept", "text") && is_named(sd, "sd"));
    WAIT_FOR(atomic_load(&sd_mounted) == mounted + 1);
    CHECK(tree_look(below, ".removed/8") == ERROR_FILE_NOT_FOUND);

    CHECK(act("save", "sd") == OK && act("unmount", "sd") == OK);
    CHECK(act("save", "sd") == ERROR_GONE && act("unmount", "sd") == ERROR_GONE);
    CHECK(act("mount", "sd") == OK && act("mount", "sd") == OK && tree_look(sd, "kept") == OK);
    CHECK(act("mount", "sd2") == ERROR_BAD_REQUEST);
}

/* Cards get the other names, whether sd is mounted or not. */
static void test_cards(void)
{
    int unmounted = atomic_load(&sd_unmounted);

    put_in(&cards[0]);
    WAIT_FOR(atomic_load(&others_mounted) == 1);
    FileTree *sd2 = card_next(sd);
    CHECK(sd2 != NULL && is_named(sd2, "sd2"));
    if (!sd2)
        return;
    tree_put(sd2, "file", "on the card");
    CHECK(tree_look(sd, "file") == ERROR_FILE_NOT_FOUND);
    take_out(&cards[0]);
    WAIT_FOR(atomic_load(&others_unmounted) == 1);
    CHECK(tree_look(sd2, "file") == ERROR_GONE && tree_has(sd, "kept", "text"));
    CHECK(card_next(NULL) == sd && card_next(sd) == NULL && atomic_load(&sd_unmounted) == unmounted);

    CHECK(card_unmount(sd) == OK);
    put_in(&cards[0]);
    WAIT_FOR(atomic_load(&others_mounted) == 2);
    CHECK(card_next(NULL) == sd2 && tree_has(sd2, "file", "on the card"));
    CHECK(tree_look(sd, "") == ERROR_GONE); /* a new card doesn't mount it */
    CHECK(card_mount(sd) == OK && tree_has(sd, "kept", "text"));
    take_out(&cards[0]);
    WAIT_FOR(atomic_load(&others_unmounted) == 2);
}

static void test_stop(void)
{
    File *file;

    CHECK(tree_open(sd, "stopped", OPEN_WRITE | OPEN_NEW, &file) == OK);
    tree_append(file, "text");
    fs_stop();
    CHECK(tree_has(below, "stopped", "text"));
    CHECK(tree_reads(file, "text") && file_close(file) == OK);
}

void kernel_main(void)
{
    static ResourceFiles files;

    make_card(&cards[0], 1000, 1);
    resolver_init();
    ramdisk_init();
    below = resource_files(&files, "/tmp", ramdisk_free);
    CHECK(tree_create_folder(below, ".removed") == OK);
    tree_put(below, ".removed/7", "left");

    fs_add_tree(below);
    fs_init();
    fs_register(&mount_events);
    drivers_start(drivers);
    fs_start();
    test_start();
    test_shared();
    test_dates();
    test_removed();
    test_unmounting();
    test_cards();
    test_stop();
    drivers_stop();
    test_end();
}

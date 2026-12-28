/* The module fs with a volume that isn't on a card: the one of ramdisk, below fs. */
#include "fs.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "resolver.h"
#include "resource-files.h"
#include "volume.h" /* the tests' own, beside this file */

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

#define DATE INT64_C(1500000000123457) /* an odd number: no card could keep it */

static Volume *sd, *below;
static atomic_int sd_mounted, sd_unmounted, others_mounted, others_unmounted;

static void mounted_event(Volume *v)
{
    if (!sd) /* the first one, inside fs_start */
        sd = v;
    atomic_fetch_add(v == sd ? &sd_mounted : &others_mounted, 1);
}

static void unmounted_event(Volume *v)
{
    atomic_fetch_add(v == sd ? &sd_unmounted : &others_unmounted, 1);
}

static MountEvents mount_events = { mounted_event, unmounted_event };

static bool is_named(Volume *v, const char *name)
{
    VolumeInfo info;

    return volume_info(v, &info) == OK && strcmp(info.name, name) == 0;
}

static int64_t date_of(Volume *v, const char *path)
{
    FileInfo info = { 0 };

    CHECK(volume_file_info(v, path, &info) == OK);
    return info.changed;
}

/* The date of the only file in this folder, as a list gives it. */
static int64_t listed_date(const char *folder)
{
    static char name[FILE_NAME_SIZE];
    FileInfo info = { 0 };
    Folder *list;

    CHECK(volume_open_folder(sd, folder, &list) == OK);
    CHECK(folder_next(list, name, &info) == OK && name[0]);
    folder_close(list);
    return info.changed;
}

/* As when a file of the PC's folder is edited on the PC. */
static void change_date_below(const char *path, int64_t date)
{
    CHECK(volume_change(below, path, &(FileChanges){ .set_changed = true, .changed = date }) == OK);
}

static Error act(const char *action, const char *name)
{
    Part *part = part_find("fs");
    char answer[100];

    return part_action_run(part, part_action_find(part, action), &name, 1, answer, sizeof answer);
}

static void test_start(void)
{
    CHECK(fs_next(NULL) == sd && sd != NULL && sd != below && fs_next(sd) == NULL);
    CHECK(is_named(sd, "sd") && atomic_load(&sd_mounted) == 1);
    CHECK(volume_look(below, ".removed/7") == ERROR_FILE_NOT_FOUND); /* it was there before */
    CHECK(volume_look(sd, ".removed") == ERROR_FILE_NOT_FOUND);
}

static void test_shared(void)
{
    volume_test_opening(sd);
    volume_test_writing(sd);
    volume_test_names(sd);
    volume_test_changes(sd);
    volume_test_open_files(sd);
    volume_test_appends(sd);
}

static void test_dates(void)
{
    FileInfo info;
    File *file;

    CHECK(volume_create_folder(sd, "dates") == OK);
    volume_put(sd, "dates/file", "text");
    change_date_below("dates/file", DATE);
    CHECK(date_of(sd, "dates/file") == DATE && listed_date("dates") == DATE);

    CHECK(volume_open(sd, "dates/file", OPEN_WRITE, &file) == OK);
    volume_append(file, " more");
    change_date_below("dates/file", DATE + 2);
    CHECK(file_info(file, &info) == OK && info.changed == DATE + 2);
    CHECK(date_of(sd, "dates/file") == DATE + 2 && listed_date("dates") == DATE + 2);
    CHECK(file_close(file) == OK);
    CHECK(date_of(sd, "dates/file") == DATE + 2 && listed_date("dates") == DATE + 2);

    CHECK(volume_rename(sd, "dates/file", "dates/renamed") == OK);
    CHECK(date_of(sd, "dates/renamed") == DATE + 2);
    change_date_below("dates", DATE);
    CHECK(date_of(sd, "dates") == DATE);
}

/* While a file is removed but still open, REMOVED_FOLDER is there, and nobody sees it. */
static void test_removed(void)
{
    uint64_t size;
    File *file;

    volume_put(sd, "removed", "text");
    unsigned count = volume_count(sd, "", "removed", &size);
    CHECK(volume_open(sd, "removed", OPEN_READ, &file) == OK && volume_remove(sd, "removed") == OK);
    CHECK(volume_is(below, ".removed", FILE_FOLDER));
    CHECK(volume_look(sd, ".removed") == ERROR_FILE_NOT_FOUND);
    CHECK(volume_count(sd, "", ".removed", &size) == count - 1 && size == UINT64_MAX);
    CHECK(volume_reads(file, "text") && file_close(file) == OK);
}

static void test_unmounting(void)
{
    int mounted = atomic_load(&sd_mounted), unmounted = atomic_load(&sd_unmounted);
    File *file;

    volume_put(sd, "kept", "text");
    CHECK(volume_open(sd, "kept", OPEN_READ, &file) == OK);
    CHECK(fs_unmount(sd) == ERROR_FILE_OPEN && volume_reads(file, "text"));
    CHECK(file_close(file) == OK && fs_unmount(sd) == OK);
    WAIT_FOR(atomic_load(&sd_unmounted) == unmounted + 1);
    CHECK(volume_look(sd, "kept") == ERROR_GONE && fs_next(NULL) == NULL);
    CHECK(fs_unmount(sd) == ERROR_GONE);
    CHECK(volume_has(below, "kept", "text"));

    /* What is left in REMOVED_FOLDER goes at the next mount. */
    volume_put(below, ".removed/8", "left");
    CHECK(fs_mount(sd) == OK && volume_has(sd, "kept", "text") && is_named(sd, "sd"));
    WAIT_FOR(atomic_load(&sd_mounted) == mounted + 1);
    CHECK(volume_look(below, ".removed/8") == ERROR_FILE_NOT_FOUND);

    CHECK(act("save", "sd") == OK && act("unmount", "sd") == OK);
    CHECK(act("save", "sd") == ERROR_GONE && act("unmount", "sd") == ERROR_GONE);
    CHECK(act("mount", "sd") == OK && act("mount", "sd") == OK && volume_look(sd, "kept") == OK);
    CHECK(act("mount", "sd2") == ERROR_BAD_REQUEST);
}

/* Cards get the other names, whether sd is mounted or not. */
static void test_cards(void)
{
    int unmounted = atomic_load(&sd_unmounted);

    put_in(&cards[0]);
    WAIT_FOR(atomic_load(&others_mounted) == 1);
    Volume *sd2 = fs_next(sd);
    CHECK(sd2 != NULL && is_named(sd2, "sd2"));
    if (!sd2)
        return;
    volume_put(sd2, "file", "on the card");
    CHECK(volume_look(sd, "file") == ERROR_FILE_NOT_FOUND);
    take_out(&cards[0]);
    WAIT_FOR(atomic_load(&others_unmounted) == 1);
    CHECK(volume_look(sd2, "file") == ERROR_GONE && volume_has(sd, "kept", "text"));
    CHECK(fs_next(NULL) == sd && fs_next(sd) == NULL && atomic_load(&sd_unmounted) == unmounted);

    CHECK(fs_unmount(sd) == OK);
    put_in(&cards[0]);
    WAIT_FOR(atomic_load(&others_mounted) == 2);
    CHECK(fs_next(NULL) == sd2 && volume_has(sd2, "file", "on the card"));
    CHECK(volume_look(sd, "") == ERROR_GONE); /* a new card doesn't mount it */
    CHECK(fs_mount(sd) == OK && volume_has(sd, "kept", "text"));
    take_out(&cards[0]);
    WAIT_FOR(atomic_load(&others_unmounted) == 2);
}

static void test_stop(void)
{
    File *file;

    CHECK(volume_open(sd, "stopped", OPEN_WRITE | OPEN_NEW, &file) == OK);
    volume_append(file, "text");
    fs_stop();
    CHECK(volume_has(below, "stopped", "text"));
    CHECK(volume_reads(file, "text") && file_close(file) == OK);
}

void kernel_main(void)
{
    static ResourceFiles files;

    make_card(&cards[0], 1000, 1);
    resolver_init();
    ramdisk_init();
    below = resource_files(&files, "/tmp", ramdisk_free);
    CHECK(volume_create_folder(below, ".removed") == OK);
    volume_put(below, ".removed/7", "left");

    fs_add_volume(below);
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

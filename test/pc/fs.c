/* The module fs on the emulator's SD card: the test moves the card's file away and puts others in
 * its place, and fs finds out by itself. */
#include "clock.h"
#include "fs.h"
#include "../kernel/card-files.h"
#include "../kernel/many-ids.h"

#include <sys/stat.h>

#include "devices/disk.h"
#include "image.h"
#include "log.h"
#include "pc.h"
#include "resolver.h"

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

static atomic_int mounted, unmounted;
static _Atomic(FileTree *) last;

static void mounted_event(const char *name)
{
    FileTree *v = card_files(name);

    CHECK(atomic_load(&mounted) == atomic_load(&unmounted));
    atomic_store(&last, v);
    atomic_fetch_add(&mounted, 1);
}

static void unmounted_event(const char *name)
{
    FileTree *v = card_files(name);

    CHECK(v == atomic_load(&last) && tree_look(v, "") == ERROR_GONE);
    atomic_fetch_add(&unmounted, 1);
}

static MountEvents events = { mounted_event, unmounted_event };

/* Does this in the folder, and waits until so many cards went and came. */
#define CHANGE(command, leave, come)                                                      \
    do {                                                                                  \
        int gone = atomic_load(&unmounted) + (leave), in = atomic_load(&mounted) + (come); \
        run(command);                                                                     \
        WAIT_FOR(atomic_load(&unmounted) == gone && atomic_load(&mounted) == in);         \
    } while (0)

static int count_in_log(const char *text)
{
    static char log[64 * 1024 + 1];
    int count = 0;

    log[log_read(log, sizeof log - 1)] = '\0';
    for (const char *at = log; (at = strstr(at, text)); at++)
        count++;
    return count;
}

/* By hand, as `do fs save sd`. */
static void save(void)
{
    const char *name = "sd";
    Part *part = part_find("fs");
    char answer[100];

    CHECK(part_action_run(part, part_action_find(part, "save"), &name, 1, answer, 100) == OK);
}

static void test_start(FileTree *v)
{
    TreeInfo info;

    CHECK(v && atomic_load(&mounted) == 1 && atomic_load(&last) == v && !card_next(v));
    CHECK(tree_info(v, &info) == OK &&
          strcmp(info.format, "FAT32") == 0 && !info.read_only);
    WAIT_FOR(count_in_log("fs: sd: mounted, FAT32, 39 MB\n") == 1);
    tree_put(v, "which", "first");
    test_many_ids("/sd", 1000);
    save();
}

static void test_out_and_in(FileTree *v)
{
    CHANGE("mv card.img first.img", 1, 0);
    CHECK(!card_next(NULL) && tree_look(v, "which") == ERROR_GONE);
    CHECK(count_in_log("fs: sd: unmounted: its card is gone\n") == 1);
    CHANGE("mv first.img card.img", 0, 1);
    CHECK(card_next(NULL) == v && tree_has(v, "which", "first"));
}

/* Between two checks: fs never sees an empty slot. */
static void test_swap(FileTree *v)
{
    TreeInfo info;

    CHANGE("ln card.img first.img && mv second.img card.img", 1, 1);
    CHECK(card_next(NULL) == v && tree_look(v, "which") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_info(v, &info) == OK && strcmp(info.format, "exFAT") == 0);
    WAIT_FOR(count_in_log("fs: sd: ignored 1 other partition\n") == 1);
    tree_put(v, "which", "second");
    test_many_ids("/sd", 1000);
}

/* Without waiting for the next check: the driver doesn't answer, is restarted, and has no card. */
static void test_out_while_open(FileTree *v)
{
    static uint8_t data[200000];
    File *file;
    Folder *root;
    size_t done;
    int gone = atomic_load(&unmounted) + 1;

    CHECK(tree_open(v, "large", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_write(file, 0, data, sizeof data, &done) == OK && file_flush(file) == OK);
    CHECK(tree_open_folder(v, "", &root) == OK);
    run("mv card.img second.img");
    CHECK(file_read(file, 0, data, sizeof data, &done) == ERROR_GONE);
    WAIT_FOR(atomic_load(&unmounted) == gone);
    CHECK(file_append(file, "x", 1, &done) == ERROR_GONE);
    CHANGE("mv second.img card.img", 0, 1);
    CHECK(file_read(file, 0, data, sizeof data, &done) == ERROR_GONE);
    CHECK(file_close(file) == ERROR_GONE);
    folder_close(root);
    CHECK(tree_has(v, "which", "second"));
}

static void test_by_hand(FileTree *v)
{
    int before = atomic_load(&mounted);

    CHECK(card_unmount(v) == OK && !card_next(NULL) && tree_look(v, "") == ERROR_GONE);
    thread_sleep(1200); /* the checks don't mount it again */
    CHECK(atomic_load(&mounted) == before && !card_next(NULL));
    CHECK(card_mount(v) == OK && card_next(NULL) == v && tree_has(v, "which", "second"));
    CHECK(atomic_load(&mounted) == before + 1);

    /* Taking it out and putting it in does. */
    CHECK(card_unmount(v) == OK);
    CHANGE("rm card.img && cp first.img card.img", 0, 1);
    CHECK(tree_has(v, "which", "first"));
}

static void test_read_only(FileTree *v)
{
    TreeInfo info;

    CHANGE("cp first.img other.img && chmod 400 other.img && mv -f other.img card.img", 1, 1);
    CHECK(tree_info(v, &info) == OK && info.read_only && tree_has(v, "which", "first"));
    CHECK(tree_create_folder(v, "a") == ERROR_FILE_READ_ONLY);
    CHECK(tree_try_open(v, "which", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(tree_remove(v, "which") == ERROR_FILE_READ_ONLY);
    WAIT_FOR(count_in_log("fs: sd: mounted, FAT32, 39 MB, read-only\n") == 1);
}

static void test_unreadable(void)
{
    const char *line = "fs: ERROR: sd: can't be mounted: no FAT, exFAT or partition table\n";

    CHANGE("truncate -s 1M other.img && mv -f other.img card.img", 1, 0);
    WAIT_FOR(count_in_log(line) == 1);
    thread_sleep(2200); /* two checks */
    CHECK(count_in_log(line) == 1 && !card_next(NULL));
}

/* A value of the first tree that `show fs` lists. */
static uint64_t tree_value(unsigned number)
{
    ValueData data[6];
    PartValue value;

    CHECK(part_value_find(part_find("fs"), "mounted", &value));
    CHECK(part_value_item(&value, 0, data, 6) == ITEM_OK);
    return data[number].unsigned_number;
}
#define FREE tree_value(3)
#define OPEN_FILES tree_value(5)

/* A file removed while two have it open, and the same card after a kill in that moment. */
static void test_removed(FileTree *v)
{
    static uint8_t data[200000];
    File *reader, *writer;
    size_t done;

    CHANGE("mv -f first.img card.img", 0, 1);
    WAIT_FOR(FREE > 0);
    uint64_t before = FREE;
    CHECK(tree_open(v, "gone", OPEN_WRITE | OPEN_NEW, &writer) == OK);
    CHECK(tree_open(v, "GONE", OPEN_READ, &reader) == OK && OPEN_FILES == 1);
    CHECK(file_write(writer, 0, data, sizeof data, &done) == OK);
    CHECK(tree_remove(v, "gone") == OK && tree_look(v, "gone") == ERROR_FILE_NOT_FOUND);
    CHECK(file_close(writer) == OK && OPEN_FILES == 1 && card_unmount(v) == ERROR_FILE_OPEN);
    CHECK(before - FREE >= sizeof data);
    run("cp card.img killed.img");
    CHECK(file_close(reader) == OK && OPEN_FILES == 0);
    CHECK(before - FREE < 2000); /* only the hidden folder is left */

    save();
    CHANGE("mv card.img first.img && mv killed.img card.img", 1, 1);
    WAIT_FOR(FREE > 0);
    /* The mark was on, so the space of the removed file stays in use. */
    CHECK(before - FREE >= sizeof data && tree_has(v, "which", "first"));
    CHANGE("mv card.img killed.img", 1, 0);
    run("fsck.fat -n killed.img >found; grep 'Dirty bit' found && "
        "! grep -i 'share\\|truncat' found && rm killed.img");

    /* Without the mark, as after a save, the mount frees it. */
    CHANGE("mv -f first.img card.img", 0, 1);
    WAIT_FOR(FREE > 0);
    before = FREE;
    CHECK(tree_open(v, "gone", OPEN_WRITE | OPEN_NEW, &writer) == OK);
    CHECK(file_write(writer, 0, data, sizeof data, &done) == OK);
    CHECK(tree_remove(v, "gone") == OK);
    save();
    run("cp card.img killed.img");
    CHECK(file_close(writer) == OK && OPEN_FILES == 0);
    save();
    CHANGE("mv card.img first.img && mv killed.img card.img", 1, 1);
    WAIT_FOR(FREE > 0);
    CHECK(before - FREE < 2000 && tree_has(v, "which", "first"));
    save(); /* emptying .removed wrote */
    CHANGE("mv card.img killed.img", 1, 0);
    run("fsck.fat -n killed.img && rm killed.img");
}

/* ---- The clock ---- */

#define NOW (INT64_C(1782000001) * 1000000 + 999999) /* 2026-06-21 00:00:01.999999 UTC */
#define HOURS(n) ((n) * INT64_C(3600000000))

static int64_t now(void)
{
    return NOW;
}

static int64_t date_of(FileTree *v, const char *path)
{
    FileInfo info;

    CHECK(tree_file_info(v, path, &info) == OK);
    return info.changed;
}

/* Exact dates are forgotten. */
static void remount(FileTree *v)
{
    CHECK(card_unmount(v) == OK && card_mount(v) == OK);
}

static void test_clock(FileTree *v)
{
    static const FileChanges first = { .set_changed = true, .changed = INT64_MIN };
    static const FileChanges last_date = { .set_changed = true, .changed = INT64_MAX };
    const int64_t even = INT64_C(1782000000) * 1000000; /* cards count in steps of 2 seconds */
    FileInfo info;
    File *file;

    CHANGE("mv -f first.img card.img", 0, 1);
    CHECK(date_of(v, "which") == INT64_C(1767225600) * 1000000); /* there was no clock */
    clock_set_source(now);
    clock_set_zone(-180);
    CHECK(clock_now() == NOW && clock_minutes_east() == -180);
    tree_put(v, "in Brazil", "x");
    CHECK(date_of(v, "in Brazil") == NOW);
    CHECK(tree_open(v, "in Brazil", OPEN_WRITE | OPEN_EMPTY, &file) == OK);
    CHECK(file_info(file, &info) == OK && info.changed == NOW && file_close(file) == OK);
    CHECK(tree_create_folder(v, "folder") == OK && date_of(v, "folder") == NOW);
    remount(v); /* from here on, the card's dates */
    CHECK(date_of(v, "in Brazil") == even && date_of(v, "folder") == even);

    /* The card has the local time, 21:00 of the day before. */
    clock_set_zone(0);
    CHECK(date_of(v, "in Brazil") == even - HOURS(3));
    clock_set_zone(330);
    tree_put(v, "in India", "x");
    remount(v);
    CHECK(date_of(v, "in India") == even);
    CHECK(tree_change(v, "in India", &first) == OK && tree_look(v, "in India") == OK);
    CHECK(date_of(v, "in India") == INT64_C(315532800) * 1000000 - HOURS(5) - HOURS(1) / 2);
    CHECK(tree_change(v, "in India", &last_date) == OK);
    CHECK(date_of(v, "in India") == INT64_C(4354819198) * 1000000 - HOURS(5) - HOURS(1) / 2);
    clock_set_zone(0);
}

void kernel_main(void)
{
    static char path[100];

    images_begin();
    run("truncate -s 40M card.img && mkfs.fat -F 32 -s 1 card.img");
    /* The second one has two partitions. */
    run("truncate -s 20M part.img && mkfs.exfat part.img && truncate -s 1M second.img && "
        "cat part.img >>second.img && truncate -s 22M second.img && "
        "printf 'label: dos\\nstart=2048, size=40960, type=7\\nstart=43008, size=1000, type=83\\n'"
        " | sfdisk second.img && rm part.img");
    snprintf(path, sizeof path, "%s/card.img", folder);
    disk_init(path);

    resolver_init();
    fs_init();
    fs_register(&events);
    drivers_start(platform_drivers);
    fs_start();
    FileTree *v = card_next(NULL);
    test_start(v);
    if (v) {
        test_out_and_in(v);
        test_swap(v);
        test_out_while_open(v);
        test_by_hand(v);
        test_read_only(v);
        test_unreadable();
        test_removed(v);
        test_clock(v);
        CHECK(card_unmount(v) == OK);
    }
    drivers_stop();
    run("fsck.fat -n card.img");
    images_end();
    test_end();
}

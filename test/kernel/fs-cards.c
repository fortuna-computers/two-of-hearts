/* The module fs with several cards, on a driver that keeps them in memory. */
#include "fs.h"
#include "memory-cards.h"
#include "volume.h" /* the tests' own, beside this file */

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

/* ---- What fs tells, as text: "+sd" was mounted and "-sd" unmounted. Two listen ---- */

typedef struct {
    char text[200];
    unsigned count; /* of events */
} Heard;

static Lock heard_lock;
static Heard first, second;
static Volume *volumes[4]; /* sd to sd4, once they were mounted */
static atomic_bool quiet;  /* only counts */
static atomic_bool remount_inside; /* the next mounted_event unmounts and mounts it again */
static atomic_bool slow_event;     /* mounted_event waits while it is set */

static int number_of(Volume *v)
{
    for (int i = 0; i < 4; i++)
        if (volumes[i] == v)
            return i + 1;
    return 0;
}

static void hear(Heard *h, char what, Volume *v)
{
    lock(&heard_lock);
    size_t used = strlen(h->text);
    int number = number_of(v);
    if (!atomic_load(&quiet))
        snprintf(h->text + used, sizeof h->text - used, "%s%c%d", used ? " " : "", what, number);
    h->count++;
    unlock(&heard_lock);
}

static void first_mounted(Volume *v)
{
    VolumeInfo info;

    /* A new one: its name says which. */
    if (!number_of(v) && volume_info(v, &info) == OK) {
        int i = info.name[2] ? info.name[2] - '1' : 0;

        CHECK(strncmp(info.name, "sd", 2) == 0 && i >= 0 && i < 4 && !volumes[i]);
        lock(&heard_lock);
        volumes[i] = v;
        unlock(&heard_lock);
    }
    hear(&first, '+', v);
    if (atomic_exchange(&remount_inside, false)) {
        volume_put(v, "from an event", "text");
        CHECK(fs_unmount(v) == OK && volume_look(v, "from an event") == ERROR_GONE);
        CHECK(fs_mount(v) == OK && volume_has(v, "from an event", "text"));
    }
    while (atomic_load(&slow_event))
        thread_sleep(1);
}

static void first_unmounted(Volume *v) { hear(&first, '-', v); }
static void second_mounted(Volume *v) { hear(&second, '+', v); }
static void second_unmounted(Volume *v) { hear(&second, '-', v); }

static MountEvents first_events = { first_mounted, first_unmounted };
static MountEvents second_events = { second_mounted, second_unmounted };

static unsigned count_heard(void)
{
    lock(&heard_lock);
    unsigned count = second.count;
    unlock(&heard_lock);
    return count;
}

/* Waits for this many events since the last time, and compares them. */
static void check_heard(int line, const char *expected, unsigned count)
{
    static unsigned before;
    char text[500];

    WAIT_FOR(count_heard() - before >= count);
    lock(&heard_lock);
    before = second.count;
    if (strcmp(first.text, expected) != 0 || strcmp(second.text, expected) != 0) {
        snprintf(text, sizeof text, "expected: %s\nfound:    %s\nand:      %s\n", expected,
                 first.text, second.text);
        test_print(text);
        test_check(false, __FILE__, line, "events");
    }
    first.text[0] = second.text[0] = '\0';
    unlock(&heard_lock);
}
#define HEARD(count, expected) check_heard(__LINE__, expected, count)

/* ---- The part ---- */

/* An item of a list, by its name, or false. */
static bool find_item(const char *list, const char *name, ValueData data[6])
{
    PartValue value;

    CHECK(part_value_find(part_find("fs"), list, &value));
    for (unsigned i = 0; part_value_item(&value, i, data, 6) == ITEM_OK; i++)
        if (strcmp(data[0].text, name) == 0)
            return true;
    return false;
}

static Error act(const char *action, const char *name, char answer[100])
{
    Part *part = part_find("fs");

    return part_action_run(part, part_action_find(part, action), &name, 1, answer, 100);
}

static bool fs_failed(Error e)
{
    PartStatus status;

    part_status(part_find("fs"), &status);
    return e == OK ? status.phase == PART_WORKING
                   : status.phase == PART_FAILED && status.error == e;
}

/* ---- Tests ---- */

/* The files of volume_content, but not the thousand of the folder "many": they are slow, and
 * test/pc/fat.c has them. */
static void put_content(Volume *v)
{
    const size_t size = 100000;
    uint8_t *data = mem_alloc(size); /* the board has no room for a static one */
    static const FileChanges executable = { .set_executable = true, .executable = true };
    static const FileChanges read_only = { .set_read_only = true, .read_only = true };
    size_t written;
    File *file;

    CHECK(data != NULL);
    for (size_t i = 0; i < size; i++)
        data[i] = volume_byte(i);
    for (size_t i = 0; i < VOLUME_CONTENTS; i++) {
        const VolumeContent *c = &volume_content[i];

        if (c->type == FILE_FOLDER) {
            CHECK(volume_create_folder(v, c->path) == OK);
        } else if (c->type == FILE_LINK) {
            CHECK(volume_create_link(v, c->path, c->target) == OK);
        } else {
            CHECK(volume_open(v, c->path, OPEN_WRITE | OPEN_NEW, &file) == OK);
            CHECK(file_write(file, 0, data, c->size, &written) == OK && written == c->size);
            CHECK(file_close(file) == OK);
        }
        if (c->executable)
            CHECK(volume_change(v, c->path, &executable) == OK);
        if (c->read_only)
            CHECK(volume_change(v, c->path, &read_only) == OK);
    }
    mem_free(data);
}

static void test_names(void)
{
    unsigned count = 0;

    CHECK(fs_next(NULL) == NULL);
    put_in(&cards[0]);
    HEARD(1, "+1");
    for (int i = 1; i < 4; i++)
        put_in(&cards[i]);
    HEARD(3, "+2 +3 +4");
    for (Volume *v = fs_next(NULL); v; v = fs_next(v))
        CHECK(count < 4 && v == volumes[count++]);
    CHECK(count == 4);

    put_in(&cards[4]); /* one too many */
    take_out(&cards[4]);
    take_out(&cards[1]);
    HEARD(1, "-2");
    CHECK(volume_look(volumes[1], "") == ERROR_GONE && fs_mount(volumes[1]) == ERROR_GONE);
    CHECK(fs_unmount(volumes[1]) == ERROR_GONE);
    CHECK(fs_next(volumes[0]) == volumes[2] && fs_next(volumes[1]) == volumes[2]);
    put_in(&cards[4]);
    HEARD(1, "+2"); /* the free name, and the same Volume */
    take_out(&cards[4]);
    HEARD(1, "-2");
    take_out(&cards[2]);
    HEARD(1, "-3");
    take_out(&cards[3]);
    HEARD(1, "-4");
    CHECK(fs_next(NULL) == volumes[0] && fs_next(volumes[0]) == NULL);
}

static void test_reading(void)
{
    put_content(volumes[0]);
    volume_test_content(volumes[0]);
    volume_test_paths(volumes[0]);
    volume_test_list(volumes[0], "", 0);
    volume_test_list(volumes[0], "folder", 0);
    volume_test_list(volumes[0], "folder/nothing", 0);
}

/* ---- Several threads ---- */

typedef struct {
    Volume *volume;
    int number;
    atomic_bool done;
} Worker;

static void work(void *arg)
{
    Worker *w = arg;
    char folder[20], path[40], text[40];

    snprintf(folder, sizeof folder, "worker%d", w->number);
    CHECK(volume_create_folder(w->volume, folder) == OK);
    for (int i = 0; i < 60; i++) {
        snprintf(path, sizeof path, "%s/%d", folder, i % 7);
        snprintf(text, sizeof text, "worker %d wrote %d", w->number, i);
        volume_put(w->volume, path, text);
        CHECK(volume_has(w->volume, path, text));
        CHECK(volume_try_folder(w->volume, "") == OK);
        if (i % 7 == 6)
            CHECK(volume_remove(w->volume, path) == OK);
    }
    atomic_store(&w->done, true);
}

static void test_threads(void)
{
    static Worker workers[4];

    put_in(&cards[1]);
    HEARD(1, "+2");
    format(&cards[2], 1);
    for (int two = 0; two < 2; two++) {
        for (int i = 0; i < 4; i++) {
            workers[i].volume = volumes[two && i % 2 ? 0 : 1];
            workers[i].number = two * 4 + i;
            atomic_store(&workers[i].done, false);
            CHECK(thread_create("worker", work, &workers[i], 16384, PRIORITY_NORMAL) != NULL);
        }
        if (two) { /* and cards that come and go meanwhile */
            put_in(&cards[2]);
            HEARD(1, "+3");
            take_out(&cards[2]);
            HEARD(1, "-3");
        }
        for (int i = 0; i < 4; i++)
            WAIT_FOR(atomic_load(&workers[i].done));
    }
}

/* ---- The card goes ---- */

static atomic_int reads;
static void read_until_gone(void *arg)
{
    uint8_t *data = mem_alloc(20000);
    File *file = arg;
    size_t got;
    Error e;

    while ((e = file_read(file, 0, data, 20000, &got)) == OK)
        atomic_fetch_add(&reads, 1);
    CHECK(e == ERROR_GONE);
    e = file_close(file); /* OK: the driver's call ended a moment before fs heard of the card */
    CHECK(e == ERROR_GONE || e == OK);
    mem_free(data);
    atomic_store(&reads, -1);
}

static void test_taken_out(void)
{
    static uint8_t data[20000];
    char name[FILE_NAME_SIZE];
    size_t done;
    FileInfo info;
    File *file, *other;
    Folder *folder;
    ValueData item[6];

    CHECK(volume_open(volumes[1], "read", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_write(file, 0, data, sizeof data, &done) == OK);
    CHECK(file_close(file) == OK);
    CHECK(volume_open(volumes[1], "read", OPEN_READ, &file) == OK);
    CHECK(volume_open(volumes[1], "other", OPEN_WRITE | OPEN_NEW, &other) == OK);
    CHECK(volume_open_folder(volumes[1], "", &folder) == OK);
    CHECK(find_item("volumes", "sd2", item) && item[5].unsigned_number == 3);
    CHECK(fs_unmount(volumes[1]) == ERROR_FILE_OPEN);

    atomic_store(&cards[1].slow, true);
    CHECK(thread_create("reader", read_until_gone, file, 16384, PRIORITY_NORMAL) != NULL);
    WAIT_FOR(atomic_load(&reads) > 0);
    take_out(&cards[1]);
    CHECK(fs_next(volumes[0]) == NULL && volume_look(volumes[1], "read") == ERROR_GONE);
    CHECK(file_append(other, "x", 1, &done) == ERROR_GONE && done == 0);
    put_in(&cards[1]); /* the same card is another one for what was open */
    HEARD(2, "-2 +2");
    WAIT_FOR(atomic_load(&reads) == -1);
    atomic_store(&cards[1].slow, false);
    CHECK(volume_look(volumes[1], "read") == OK);
    CHECK(file_append(other, "x", 1, &done) == ERROR_GONE && file_info(other, &info) == ERROR_GONE);
    CHECK(file_flush(other) == ERROR_GONE && file_set_size(other, 1) == ERROR_GONE);
    CHECK(folder_next(folder, name, &info) == ERROR_GONE);
    CHECK(find_item("volumes", "sd2", item) && item[5].unsigned_number == 0);
    CHECK(file_close(other) == ERROR_GONE);
    folder_close(folder);
    CHECK(fs_unmount(volumes[1]) == OK && fs_mount(volumes[1]) == OK);
    HEARD(2, "-2 +2");
}

/* Free memory once all is calm. */
static size_t free_memory(size_t expected)
{
    MemInfo info;

    for (int i = 0; i < 1000; i++) {
        mem_info(&info);
        if (info.free == expected)
            break;
        thread_sleep(1);
    }
    return info.free;
}

static void test_swaps(void)
{
    size_t before = free_memory(0);

    atomic_store(&quiet, true);
    for (int i = 0; i < 100; i++) {
        File *file;
        Folder *folder;
        unsigned heard = count_heard();

        CHECK(volume_open(volumes[1], "open", OPEN_WRITE | OPEN_CREATE, &file) == OK);
        CHECK(volume_open_folder(volumes[1], "", &folder) == OK);
        take_out(&cards[1]);
        put_in(&cards[1]);
        if (i % 2) /* closed before or after the next one is there */
            WAIT_FOR(count_heard() == heard + 2);
        CHECK(file_close(file) == ERROR_GONE);
        folder_close(folder);
        WAIT_FOR(count_heard() == heard + 2);
    }
    atomic_store(&quiet, false);
    HEARD(200, "");
    CHECK(free_memory(before) == before);
}

static void test_by_hand(void)
{
    char answer[100];
    ValueData item[6];

    CHECK(act("unmount", "sd2", answer) == OK && !answer[0]);
    HEARD(1, "-2");
    CHECK(volume_look(volumes[1], "") == ERROR_GONE && !find_item("volumes", "sd2", item));
    CHECK(act("unmount", "sd2", answer) == ERROR_GONE && strcmp(answer, "sd2 isn't mounted") == 0);
    CHECK(act("unmount", "sd3", answer) == ERROR_BAD_REQUEST &&
          strcmp(answer, "there is no card sd3") == 0);
    CHECK(fs_failed(OK)); /* it isn't a problem */
    CHECK(act("mount", "sd2", answer) == OK && act("mount", "sd2", answer) == OK);
    HEARD(1, "+2");

    CHECK(fs_unmount(volumes[1]) == OK);
    take_out(&cards[1]);
    put_in(&cards[1]);
    HEARD(2, "-2 +2");

    /* A restart of the driver isn't seen, and what was unmounted by hand stays so. */
    CHECK(fs_unmount(volumes[1]) == OK);
    HEARD(1, "-2");
    CHECK(driver_restart(&driver.common) == OK);
    thread_sleep(100);
    CHECK(volume_look(volumes[0], "") == OK && volume_look(volumes[1], "") == ERROR_GONE);
    CHECK(fs_mount(volumes[1]) == OK);
    HEARD(1, "+2");
}

static void test_inside_event(void)
{
    CHECK(fs_unmount(volumes[1]) == OK);
    HEARD(1, "-2");
    atomic_store(&remount_inside, true);
    CHECK(fs_mount(volumes[1]) == OK);
    HEARD(3, "+2 -2 +2"); /* the second one too, in this order */

    /* While one event runs, the calls of others don't wait for it. */
    CHECK(fs_unmount(volumes[1]) == OK);
    HEARD(1, "-2");
    atomic_store(&slow_event, true);
    put_in(&cards[2]); /* fs's thread stays in its event */
    WAIT_FOR(fs_next(volumes[1]) == volumes[2]);
    thread_sleep(20);
    CHECK(fs_mount(volumes[1]) == OK && volume_look(volumes[1], "") == OK);
    atomic_store(&slow_event, false);
    HEARD(2, "+3 +2");
    take_out(&cards[2]);
    HEARD(1, "-3");
}

static void test_problems(void)
{
    char answer[100], text[200];
    ValueData item[6];

    memset(cards[2].data, 0, 512);
    put_in(&cards[2]);
    WAIT_FOR(find_item("problems", "sd3", item));
    CHECK(strcmp(item[1].text, "no FAT, exFAT or partition table") == 0);
    CHECK(fs_failed(ERROR_NOT_SUPPORTED) && fs_next(volumes[1]) == NULL);
    CHECK(part_problems(part_find("fs"), text, sizeof text) > 0);
    CHECK(strcmp(text, "fs: failed: not supported\n") == 0);
    CHECK(act("mount", "sd3", answer) == ERROR_NOT_SUPPORTED &&
          strcmp(answer, "no FAT, exFAT or partition table") == 0);
    CHECK(volume_look(volumes[0], "") == OK); /* the others work */
    format(&cards[2], 1);
    CHECK(act("mount", "sd3", answer) == OK && fs_failed(OK));
    CHECK(!find_item("problems", "sd3", item));
    HEARD(1, "+3");
    take_out(&cards[2]);

    cards[3].sector_size = 4096;
    put_in(&cards[3]);
    WAIT_FOR(find_item("problems", "sd3", item));
    CHECK(strcmp(item[1].text, "its sectors have 4096 bytes, not 512") == 0);
    take_out(&cards[3]);
    CHECK(fs_failed(OK) && !find_item("problems", "sd3", item));
    cards[3].sector_size = 512;
    HEARD(1, "-3");
}

static void test_values(void)
{
    ValueData item[6];
    VolumeInfo info;

    cards[3].read_only = true;
    put_in(&cards[3]);
    HEARD(1, "+3");
    WAIT_FOR(find_item("volumes", "sd3", item) && item[2].unsigned_number > 0);
    CHECK(volume_info(volumes[2], &info) == OK && info.read_only && item[4].boolean);
    CHECK(strcmp(info.name, "sd3") == 0 && strcmp(info.format, "FAT12") == 0);
    CHECK(strcmp(item[1].text, "FAT12") == 0 && item[2].unsigned_number == info.size &&
          item[3].unsigned_number == info.free);
    CHECK(volume_create_folder(volumes[2], "a") == ERROR_FILE_READ_ONLY);

    /* The free space follows what is written, without asking for it. */
    CHECK(find_item("volumes", "sd2", item));
    uint64_t before = item[3].unsigned_number;
    CHECK(volume_create_folder(volumes[1], "takes space") == OK);
    CHECK(find_item("volumes", "sd2", item) && item[3].unsigned_number < before);
    CHECK(volume_remove(volumes[1], "takes space") == OK);
    CHECK(find_item("volumes", "sd2", item) && item[3].unsigned_number == before);
}

void kernel_main(void)
{
    lock_init(&heard_lock);
    make_card(&cards[0], 8000, 2);
    for (size_t i = 1; i < CARDS; i++)
        make_card(&cards[i], 1000, 1);

    fs_init();
    fs_register(&first_events);
    fs_register(&second_events);
    drivers_start(drivers);
    fs_start();
    test_names();
    test_reading();
    test_threads();
    test_taken_out();
    test_swaps();
    test_by_hand();
    test_inside_event();
    test_problems();
    test_values();
    drivers_stop();
    CHECK(fs_next(NULL) == NULL);
    test_end();
}

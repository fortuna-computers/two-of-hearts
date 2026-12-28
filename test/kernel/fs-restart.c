/* The module fs when the disk's driver is restarted, fails, or loses its card, and when a sector
 * can't be written. */
#include "fs.h"
#include "memory-cards.h"
#include "resolver.h"
#include "card-files.h"

#define WAIT_FOR(condition) \
    while (!(condition))    \
    thread_sleep(1)

static atomic_int mounted, unmounted;

static void mounted_event(const char *name) { (void)name; atomic_fetch_add(&mounted, 1); }
static void unmounted_event(const char *name) { (void)name; atomic_fetch_add(&unmounted, 1); }
static MountEvents events = { mounted_event, unmounted_event };

#define SIZE 20000
static uint8_t *data, *found; /* the board has no room for static ones */

static bool needs_repair(void)
{
    ValueData item[8];
    PartValue value;

    CHECK(part_value_find(part_find("fs"), "mounted", &value));
    CHECK(part_value_item(&value, 0, item, 8) == ITEM_OK);
    return item[7].boolean;
}

static unsigned unsaved(void)
{
    ValueData item[8];
    PartValue value;

    CHECK(part_value_find(part_find("fs"), "mounted", &value));
    CHECK(part_value_item(&value, 0, item, 8) == ITEM_OK);
    return item[6].unsigned_number;
}

static Error save(void)
{
    const char *name = "sd";
    Part *part = part_find("fs");
    char answer[100];

    return part_action_run(part, part_action_find(part, "save"), &name, 1, answer, sizeof answer);
}

static unsigned restarts(void)
{
    PartCounts counts;

    part_counts(&driver.common.part, &counts);
    return counts.restarts;
}

/* The sector of the card that begins with this text, or 0. */
static unsigned find_sector(const char *text)
{
    for (unsigned i = 1; i < cards[0].sectors; i++)
        if (memcmp(cards[0].data + i * 512, text, strlen(text)) == 0)
            return i;
    return 0;
}

static File *open_new(FileTree *v, const char *path)
{
    File *file;

    CHECK(tree_open(v, path, OPEN_WRITE | OPEN_NEW, &file) == OK);
    return file;
}

/* In the middle of a write, and of a read: nobody notices. */
static void test_restart(FileTree *v)
{
    File *file = open_new(v, "restarted");
    unsigned before = restarts();
    size_t done;

    CHECK(file_write(file, 0, data, 10000, &done) == OK && save() == OK && unsaved() == 0);
    atomic_store(&unanswered, 1);
    CHECK(file_write(file, 10000, data + 10000, 10000, &done) == OK && done == 10000);
    CHECK(restarts() == before + 1 && file_flush(file) == OK && !needs_repair());
    atomic_store(&unanswered, 1);
    CHECK(file_read(file, 0, found, SIZE, &done) == OK && done == SIZE);
    CHECK(memcmp(data, found, SIZE) == 0 && restarts() == before + 2);
    CHECK(file_append(file, "x", 1, &done) == OK && file_close(file) == OK);
    CHECK(atomic_load(&mounted) == 1 && atomic_load(&unmounted) == 0 && !needs_repair());
}

/* The disk had something to save when it was restarted. */
static void test_lost(FileTree *v)
{
    File *file = open_new(v, "lost");
    char text[200];
    size_t done;

    CHECK(save() == OK);
    CHECK(file_write(file, 0, data, SIZE, &done) == OK);
    CHECK(driver_restart(&driver.common) == OK);
    CHECK(save() == OK && needs_repair());
    CHECK(part_problems(part_find("fs"), text, sizeof text) > 0);
    CHECK(strcmp(text, "fs: no_repair_needed is 3, normally at least 4\n") == 0);
    CHECK(file_close(file) == OK && save() == OK && needs_repair()); /* it stays */
    CHECK(card_unmount(v) == OK && card_mount(v) == OK && !needs_repair()); /* a FAT12 has no mark */
}

/* Waits for the thread fs to save by itself. */
static void test_damaged(FileTree *v)
{
    File *bad = open_new(v, "bad"), *good = open_new(v, "good");
    size_t done;

    tree_append(bad, "in the bad sector");
    tree_append(good, "in the good one");
    WAIT_FOR(unsaved() == 0);
    atomic_store(&bad_sector, find_sector("in the bad sector"));
    CHECK(atomic_load(&bad_sector) > 0);
    CHECK(file_write(bad, 0, "BAD", 3, &done) == OK && file_write(good, 0, "GOOD", 4, &done) == OK);
    WAIT_FOR(unsaved() == 1);
    CHECK(find_sector("GOODhe good one") > 0 && file_append(good, "!", 1, &done) == OK);
    CHECK(file_append(bad, "!", 1, &done) == ERROR_DISK_DAMAGED && done == 0); /* once */
    CHECK(file_append(bad, "!", 1, &done) == OK);
    CHECK(file_flush(bad) == ERROR_DISK_DAMAGED);
    atomic_store(&bad_sector, 0);
    CHECK(file_flush(bad) == OK && find_sector("BADthe bad sector!") > 0);
    CHECK(file_close(bad) == OK && file_close(good) == OK);
}

static void check_gone(FileTree *v, File *file, int gone, int come)
{
    size_t done;

    WAIT_FOR(atomic_load(&unmounted) == gone && atomic_load(&mounted) == come);
    CHECK(file_append(file, "x", 1, &done) == ERROR_GONE);
    CHECK(file_read(file, 0, found, 1, &done) == ERROR_GONE && file_close(file) == ERROR_GONE);
    CHECK(tree_look(v, "") == (card_next(NULL) ? OK : ERROR_GONE));
}

static void swap(void) { cards[0].serial++; }
static void remove_card(void) { cards[0].device = NULL; }

static void test_gone(FileTree *v)
{
    int gone = atomic_load(&unmounted), come = atomic_load(&mounted);
    File *file = open_new(v, "swapped");
    size_t done;

    /* Another card after the restart. */
    CHECK(file_write(file, 0, data, SIZE, &done) == OK);
    when_stopped = swap;
    CHECK(driver_restart(&driver.common) == OK);
    check_gone(v, file, ++gone, ++come);

    /* None. */
    file = open_new(v, "taken out");
    when_stopped = remove_card;
    atomic_store(&unanswered, 1);
    CHECK(file_write(file, 0, data, SIZE, &done) == ERROR_GONE);
    check_gone(v, file, ++gone, come);
    put_in(&cards[0]);
    come++;
    WAIT_FOR(atomic_load(&mounted) == come);

    /* The driver fails for good. */
    file = open_new(v, "failed");
    atomic_store(&start_fails, true);
    atomic_store(&unanswered, 1);
    CHECK(file_write(file, 0, data, SIZE, &done) == ERROR_GONE);
    check_gone(v, file, ++gone, come);
    atomic_store(&start_fails, false);
    CHECK(driver_restart(&driver.common) == OK);
    come++;
    WAIT_FOR(atomic_load(&mounted) == come);
}

static atomic_bool pulled_out;

static Error check(void)
{
    if (atomic_load(&pulled_out) && cards[0].device)
        take_out(&cards[0]);
    return OK;
}

/* A driver that can tell whether there is a card isn't restarted. The same card back is another. */
static void test_pulled_out(FileTree *v, bool replacing)
{
    int gone = atomic_load(&unmounted), come = atomic_load(&mounted);
    File *file = open_new(v, "pulled out");
    unsigned before = restarts();
    size_t done;

    CHECK(file_flush(file) == OK);
    atomic_store(&pulled_out, true);
    atomic_store(&unanswered, 1);
    CHECK((replacing ? file_replace(file, data, SIZE) : file_write(file, 0, data, SIZE, &done)) ==
          ERROR_GONE);
    CHECK(restarts() == before);
    WAIT_FOR(atomic_load(&unmounted) == gone + 1);
    atomic_store(&pulled_out, false);
    put_in(&cards[0]);
    check_gone(v, file, gone + 1, come + 1);
    CHECK(tree_look(v, "restarted") == OK);
}

static void test_stop(FileTree *v)
{
    File *file = open_new(v, "stopped");

    tree_append(file, "saved when it stops");
    CHECK(find_sector("saved when it stops") == 0);
    fs_stop();
    CHECK(find_sector("saved when it stops") > 0 && unsaved() == 0);
    CHECK(file_close(file) == OK);
}

void kernel_main(void)
{
    data = mem_alloc(SIZE);
    found = mem_alloc(SIZE);
    CHECK(data && found);
    for (size_t i = 0; i < SIZE; i++)
        data[i] = tree_byte(i);
    make_card(&cards[0], 2000, 1);
    cards[0].inserted_at_start = true;
    driver.check = check;
    fs_stop(); /* does nothing yet */
    resolver_init();
    fs_init();
    fs_register(&events);
    drivers_start(drivers);
    cards[0].inserted_at_start = false;
    fs_start();
    FileTree *v = card_next(NULL);
    CHECK(v != NULL);
    if (v) {
        test_restart(v);
        test_lost(v);
        atomic_store(&mounted, 0);
        atomic_store(&unmounted, 0);
        test_damaged(v);
        test_gone(v);
        test_pulled_out(v, false);
        CHECK(tree_remove(v, "pulled out") == OK);
        test_pulled_out(v, true);
        test_stop(v);
    }
    drivers_stop();
    test_end();
}

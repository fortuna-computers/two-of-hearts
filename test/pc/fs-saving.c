/* fs saves the emulator's card by itself: when it is idle, copies of its file are complete, as
 * fsck sees them, and without the "not finished" mark. */
#include "fs.h"
#include "../kernel/card-files.h"

#include "image.h"
#include "pc.h"
#include "resolver.h"

/* Copies the card and checks it. The writes of the thread fs are over by then. */
static void check_copy(const char *check)
{
    run("cp --sparse=always card.img copy.img && %s copy.img", check);
}

static void test_idle(FileTree *v, const char *check)
{
    static uint8_t data[30000];
    size_t done;
    File *file;

    CHECK(tree_open(v, "open", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_write(file, 0, data, sizeof data, &done) == OK);
    CHECK(tree_create_folder(v, "folder") == OK && tree_rename(v, "open", "folder/open") == OK);
    tree_append(file, "the end");
    thread_sleep(1500);
    check_copy(check);
    run("LC_ALL=C grep -c 'the end' copy.img");

    /* Who never stops writing is saved too, 5 seconds after the first write. */
    uint64_t start = time_now_us();
    tree_append(file, "never stops");
    while (time_now_us() - start < 4500000) {
        tree_append(file, ".");
        thread_sleep(100);
    }
    run("! grep 'never stops' card.img");
    while (time_now_us() - start < 5500000) {
        tree_append(file, ".");
        thread_sleep(100);
    }
    run("grep 'never stops' card.img");
    CHECK(file_close(file) == OK);
}

void kernel_main(void)
{
    static char path[100];

    images_begin();
    run("truncate -s 8M card.img && mkfs.fat -F 16 -s 1 card.img");
    run("truncate -s 4M other.img && mkfs.exfat -c 512 other.img");
    snprintf(path, sizeof path, "%s/card.img", folder);
    disk_init(path);
    resolver_init();
    fs_init();
    drivers_start(platform_drivers);
    fs_start();
    FileTree *v = card_next(NULL);
    CHECK(v != NULL);
    if (v) {
        test_idle(v, "fsck.fat -n");
        run("mv card.img first.img && mv other.img card.img");
        while (tree_look(v, "folder") != ERROR_FILE_NOT_FOUND)
            thread_sleep(10);
        tree_put(v, "a file", "x");
        thread_sleep(1500);
        check_copy("fsck.exfat -n");
        run("test $(od -An -tu1 -j106 -N1 copy.img) = 0"); /* fsck.exfat doesn't say it */
        tree_put(v, "a file", "y");
        run("test $(od -An -tu1 -j106 -N1 card.img) = 2");
        fs_stop();
        run("test $(od -An -tu1 -j106 -N1 card.img) = 0");
    }
    drivers_stop();
    images_end();
    test_end();
}

/* The tests that all files must pass, on those in memory. */
#include "ramdisk.h"
#include "resolver.h"

#include "resource-files.h"
#include "file-tests.h"

static void put_many(FileTree *v)
{
    char path[40], text[8];

    for (int n = 0; n < MANY; n++) {
        snprintf(path, sizeof path, "many/file%d.txt", n);
        snprintf(text, sizeof text, "%d", n);
        tree_put(v, path, text);
    }
}

void kernel_main(void)
{
    static ResourceFiles files;

    resolver_init();
    ramdisk_init();

    FileTree *v = resource_files(&files, "/tmp", ramdisk_free);
    tree_put_content(v);
    put_many(v);
    tree_test_reading(v, 0);
    tree_test_opening(v);
    tree_test_writing(v);
    tree_test_replacing(v);
    tree_test_names(v);
    tree_test_changes(v);
    tree_test_open_files(v);
    tree_test_appends(v);
    resource_test_name(v);
    tree_test_full(v);
    test_end();
}

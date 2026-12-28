/* The tests that all files must pass, on those in memory. */
#include "ramdisk.h"
#include "resolver.h"

#include "resource-files.h"
#include "volume.h" /* the tests' own, beside this file */

static void put_many(Volume *v)
{
    char path[40], text[8];

    for (int n = 0; n < MANY; n++) {
        snprintf(path, sizeof path, "many/file%d.txt", n);
        snprintf(text, sizeof text, "%d", n);
        volume_put(v, path, text);
    }
}

void kernel_main(void)
{
    static ResourceFiles files;

    resolver_init();
    ramdisk_init();

    Volume *v = resource_files(&files, "/tmp", ramdisk_free);
    volume_put_content(v);
    put_many(v);
    volume_test_reading(v, 0);
    volume_test_opening(v);
    volume_test_writing(v);
    volume_test_names(v);
    volume_test_changes(v);
    volume_test_open_files(v);
    volume_test_appends(v);
    volume_test_full(v);
    test_end();
}

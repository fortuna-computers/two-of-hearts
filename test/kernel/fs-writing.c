/* The tests of writing that any Volume must pass, on one of the module fs. */
#include "fs.h"
#include "memory-cards.h"
#include "resolver.h"
#include "volume.h" /* the tests' own, beside this file */

void kernel_main(void)
{
    make_card(&cards[0], 8000, 2);
    cards[0].inserted_at_start = true;
    resolver_init();
    fs_init();
    drivers_start(drivers);
    fs_start();

    Volume *v = fs_next(NULL); /* it was in at the start */
    CHECK(v != NULL);
    if (v) {
        volume_test_opening(v);
        volume_test_card_names(v);
        volume_test_writing(v);
        volume_test_names(v);
        volume_test_changes(v);
        volume_test_open_files(v);
        volume_test_appends(v);
        volume_test_full(v);
        /* The same after mounting it again. */
        CHECK(fs_unmount(v) == OK && fs_mount(v) == OK);
        volume_test_changed(v);
    }
    drivers_stop();
    test_end();
}

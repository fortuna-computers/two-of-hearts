/* The tests of writing that any FileTree must pass, on one of the module fs. */
#include "fs.h"
#include "memory-cards.h"
#include "resolver.h"
#include "card-files.h"
#include "folder-tests.h"

/* A name that only a card refuses, after a good change: nothing is made. */
static void test_card_changes(FileTree *v)
{
    static const char *const bad[] = { "a.", "a ", "a:b" };
    OpenResource *open;

    CHECK(resolver_open("/sd", OPEN_READ, &open) == OK && resolver_begin(open, &db) == OK);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char key[20];

        snprintf(key, sizeof key, "%s/type", bad[i]);
        CHECK(UPDATE(set_empty("good"), set_text("good/type", "folder"), set_empty(bad[i]),
                     set_text(key, "folder")) == ERROR_FILE_BAD_NAME);
        CHECK(tree_look(v, "good") == ERROR_FILE_NOT_FOUND);
    }
    CHECK(UPDATE({ .action = DB_REMOVE, .key = ".removed" }) == ERROR_FILE_NOT_FOUND);
    resolver_end(open);
    resolver_close(open);
}

void kernel_main(void)
{
    make_card(&cards[0], 8000, 2);
    cards[0].inserted_at_start = true;
    resolver_init();
    fs_init();
    drivers_start(drivers);
    fs_start();

    FileTree *v = card_next(NULL); /* it was in at the start */
    CHECK(v != NULL);
    if (v) {
        tree_test_opening(v);
        tree_test_card_names(v);
        tree_test_writing(v);
        tree_test_replacing(v);
        tree_test_names(v);
        tree_test_changes(v);
        tree_test_open_files(v);
        tree_test_appends(v);
        resource_test_name(v);
        card_test_name(v);
        folder_test_database(v, "/sd/db");
        test_card_changes(v);
        tree_test_full(v);
        /* The same after mounting it again. */
        CHECK(card_unmount(v) == OK && card_mount(v) == OK);
        tree_test_changed(v);
    }
    drivers_stop();
    test_end();
}

/* The paths of the cards, which fs registers as they come and go, and of /tmp and /rom. */
#include "database.h"
#include "card-files.h"

#include "fs.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "rom.h"

/* OK, or the error of opening it. */
static Error look(const char *path, ResourceType *type)
{
    OpenResource *open;
    Resource *resource;
    Error e = resolver_open(path, OPEN_READ, &open);

    if (e != OK)
        return e;
    e = resolver_begin(open, &resource);
    if (e == OK) {
        *type = resource->type;
        resolver_end(open);
    }
    resolver_close(open);
    return e;
}

/* Waits until the path gives this error, or is found: fs's thread tells of the cards. */
static bool becomes(const char *path, Error expected)
{
    ResourceType type;

    WAIT_SOON(look(path, &type) == expected);
    return look(path, &type) == expected;
}

static bool is(const char *path, ResourceType expected)
{
    ResourceType type;

    return look(path, &type) == OK && type == expected;
}

static void test_fixed(void)
{
    ResourceType type;

    CHECK(is("/tmp", RESOURCE_FOLDER));
    /* Without a good image it is registered all the same, and answers so. */
    Error e = look("/rom", &type);
    CHECK(e == OK ? type == RESOURCE_FOLDER : e == ERROR_GONE);
}

static void test_card(void)
{
    static ResourceFiles files;
    ResourceType type;
    OpenResource *open;
    Resource *resource;
    File *file;

    CHECK(look("/sd", &type) == ERROR_FILE_NOT_FOUND);
    CHECK(look("/dev/sd", &type) == ERROR_FILE_NOT_FOUND);
    put_in(&cards[0]);
    CHECK(becomes("/sd", OK) && is("/sd", RESOURCE_FOLDER) && is("/dev/sd", RESOURCE_FOLDER));
    FileTree *sd = card_next(NULL);

    CHECK(tree_create_folder(sd, "music") == OK);
    CHECK(tree_open(sd, "music/a.mp3", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_close(file) == OK);
    CHECK(tree_create_link(sd, "songs", "music") == OK);
    CHECK(tree_create_link(resource_files(&files, "/tmp", ramdisk_free), "card", "/sd/songs") == OK);
    CHECK(is("/sd/music/a.mp3", RESOURCE_FILE) && is("/sd/songs/a.mp3", RESOURCE_FILE));
    CHECK(is("/tmp/card/a.mp3", RESOURCE_FILE));
    CHECK(look("/sd/none", &type) == ERROR_FILE_NOT_FOUND);

    /* The card goes: what was open says so. */
    CHECK(resolver_open("/tmp/card/a.mp3", OPEN_READ, &open) == OK);
    take_out(&cards[0]);
    CHECK(becomes("/sd", ERROR_FILE_NOT_FOUND) && becomes("/dev/sd", ERROR_FILE_NOT_FOUND));
    CHECK(becomes("/tmp/card", ERROR_FILE_NOT_FOUND));
    CHECK(resolver_begin(open, &resource) == ERROR_GONE);
    put_in(&cards[0]);
    CHECK(becomes("/sd/music/a.mp3", OK));
    CHECK(resolver_begin(open, &resource) == ERROR_GONE);
    resolver_close(open);
}

/* Moves in a card, where a name has no fixed capitals, and from another device. */
static void test_moves(void)
{
    Database *sd, *music, *tmp;
    char name[32];
    DbValue value = { 0 };
    Keys *keys;

    CHECK(db_open("/sd", OPEN_WRITE, &sd, NULL, 0) == OK);
    CHECK(db_open("/sd/music", OPEN_WRITE, &music, NULL, 0) == OK);
    CHECK(db_open("/tmp", OPEN_WRITE, &tmp, NULL, 0) == OK);
    CHECK(db_move(sd, "music", sd, "Music", false) == OK && db_flush(sd) == OK);
    CHECK(db_keys_start(sd, "", &keys) == OK);
    do
        CHECK(db_keys_next(keys, name, sizeof name, &value) == OK);
    while (strcmp(name, "songs") == 0);
    CHECK(strcmp(name, "Music") == 0);
    db_keys_end(keys);
    CHECK(db_move(music, "a.mp3", sd, "b.mp3", false) == OK && is("/sd/music/a.mp3", RESOURCE_FILE));
    CHECK(db_flush(music) == OK && is("/sd/b.mp3", RESOURCE_FILE));
    CHECK(db_move(sd, "b.mp3", music, "a.mp3", false) == OK && db_close(music) == OK);
    CHECK(db_move(sd, "Music", tmp, "music", false) == ERROR_NOT_SUPPORTED);
    CHECK(db_move(tmp, "card", sd, "card", false) == ERROR_NOT_SUPPORTED);
    CHECK(db_close(sd) == OK && db_close(tmp) == OK && is("/sd/music/a.mp3", RESOURCE_FILE));
}

static void test_more_cards(void)
{
    static const char *const paths[] = { "/sd", "/sd2", "/sd3", "/sd4" };
    ResourceType type;

    for (int i = 1; i < 4; i++) {
        put_in(&cards[i]);
        CHECK(becomes(paths[i], OK));
    }
    take_out(&cards[2]);
    CHECK(becomes("/sd3", ERROR_FILE_NOT_FOUND) && becomes("/sd4", OK));
    put_in(&cards[2]); /* the number that is free */
    CHECK(becomes("/sd3", OK));

    /* Unmounted, it is still in. */
    FileTree *second = card_next(card_next(NULL));
    CHECK(card_unmount(second) == OK && becomes("/sd2", ERROR_FILE_NOT_FOUND));
    CHECK(look("/dev/sd2", &type) == OK);
    CHECK(card_mount(second) == OK && becomes("/sd2", OK));
}

void kernel_main(void)
{
    for (int i = 0; i < 4; i++)
        make_card(&cards[i], 1000, 1);
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    drivers_start(drivers);
    fs_start();
    test_fixed();
    test_card();
    test_moves();
    test_more_cards();
    drivers_stop();
    test_end();
}

/* What view registers: /tmp, /rom, and the cards as they come and go. */
#include "view.h"

#include "fs.h"
#include "memory-cards.h"
#include "ramdisk.h"
#include "resolver.h"
#include "rom.h"

/* Waits until the path gives this error, or is found: fs's thread tells of the cards. */
static bool becomes(const char *path, Error expected)
{
    Found found;

    WAIT_SOON(resolver_find(path, &found) == expected);
    return resolver_find(path, &found) == expected;
}

static void test_fixed(void)
{
    Found found;

    CHECK(resolver_find("/tmp", &found) == OK && found.what->type == ROW_VOLUME);
    CHECK(found.what->volume == ramdisk_volume() && !found.inside[0]);
    /* Without a good image it is registered all the same, and its volume answers. */
    Error e = resolver_find("/rom", &found);
    CHECK(e == OK ? found.what->volume == rom_volume() : e == ERROR_GONE);
}

static void test_card(void)
{
    static const Row *what;
    Found found, again;
    FileInfo info;
    File *file;

    CHECK(resolver_find("/sd", &found) == ERROR_FILE_NOT_FOUND);
    put_in(&cards[0]);
    CHECK(becomes("/sd", OK));
    CHECK(resolver_find("/sd", &found) == OK && found.what->type == ROW_VOLUME);
    what = found.what;
    Volume *sd = what->volume;
    CHECK(sd == fs_next(NULL) && strcmp(fs_name(sd), "sd") == 0);

    CHECK(volume_create_folder(sd, "music") == OK);
    CHECK(volume_open(sd, "music/a.mp3", OPEN_WRITE | OPEN_NEW, &file) == OK);
    CHECK(file_close(file) == OK);
    CHECK(volume_create_link(sd, "songs", "music") == OK);
    CHECK(volume_create_link(ramdisk_volume(), "card", "/sd/songs") == OK);
    CHECK(resolver_find("/sd/music/a.mp3", &found) == OK && found.what == what);
    CHECK(strcmp(found.inside, "music/a.mp3") == 0);
    CHECK(resolver_find("/sd/songs/a.mp3", &found) == OK && found.what == what);
    CHECK(strcmp(found.inside, "music/a.mp3") == 0);
    CHECK(resolver_find("/tmp/card/a.mp3", &found) == OK && found.what == what);
    CHECK(strcmp(found.inside, "music/a.mp3") == 0);
    CHECK(resolver_find("/sd/none", &again) == ERROR_FILE_NOT_FOUND);

    /* The card goes: what was found says so, and its memory is still good. */
    take_out(&cards[0]);
    CHECK(volume_file_info(found.what->volume, found.inside, &info) == ERROR_GONE);
    CHECK(becomes("/sd", ERROR_FILE_NOT_FOUND) && becomes("/tmp/card", ERROR_FILE_NOT_FOUND));
    CHECK(strcmp(fs_name(sd), "sd") == 0);
    put_in(&cards[0]);
    CHECK(becomes("/sd/music/a.mp3", OK));
    CHECK(resolver_find("/sd", &found) == OK && found.what == what);
}

static void test_more_cards(void)
{
    static const char *const paths[] = { "/sd", "/sd2", "/sd3", "/sd4" };
    Found found;

    for (int i = 1; i < 4; i++) {
        put_in(&cards[i]);
        CHECK(becomes(paths[i], OK));
    }
    for (int i = 0; i < 4; i++)
        CHECK(resolver_find(paths[i], &found) == OK &&
              strcmp(fs_name(found.what->volume), paths[i] + 1) == 0);
    take_out(&cards[1]);
    CHECK(becomes("/sd2", ERROR_FILE_NOT_FOUND) && becomes("/sd3", OK));

    CHECK(resolver_find("/sd3", &found) == OK);
    Volume *third = found.what->volume;
    CHECK(fs_unmount(third) == OK && becomes("/sd3", ERROR_FILE_NOT_FOUND));
    CHECK(fs_mount(third) == OK && becomes("/sd3", OK));
}

void kernel_main(void)
{
    for (int i = 0; i < 4; i++)
        make_card(&cards[i], 1000, 1);
    resolver_init();
    fs_init();
    ramdisk_init();
    rom_init();
    view_init();
    drivers_start(drivers);
    fs_start();
    test_fixed();
    test_card();
    test_more_cards();
    drivers_stop();
    test_end();
}

/* The files of /rom, from the image of test/make-rom.sh. */
#include "rom.h"

#include "log.h"
#include "part.h"
#include "resolver.h"
#include "rom-table.h" /* made with the image */

#define TREE_FROM_LINUX
#include "resource-files.h"
#include "file-tests.h"

/* In the main folder, besides tree_content: 4095.bin, 4096.bin, 4097.bin, 300000.bin, A.txt,
 * a.txt, settings.toml, sorting, settings, sounds, lib, bin and programs, which is empty in the emulator. */
#define MORE 13
#define LARGE 300000
#define SECOND INT64_C(1000000)

static FileTree *v;

static uint64_t read_value(const char *name)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("rom"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.unsigned_number;
}

static void test_dates(void)
{
    static const struct {
        const char *path;
        int64_t changed;
    } dates[] = {
        { "many/file7.txt", 1767323045 * SECOND }, /* 2026-01-02 03:04:05 */
        { "one", -SECOND / 2 }, /* before 1970 */
        { "folder/inside.txt", 1709214358 * SECOND + 123456 },
        { "link", 2219900889 * SECOND }, /* the link's own; more than 32 bits */
        { "folder", 1735689600 * SECOND },
    };
    FileInfo info;

    for (size_t i = 0; i < sizeof dates / sizeof dates[0]; i++)
        CHECK(tree_file_info(v, dates[i].path, &info) == OK &&
              info.changed == dates[i].changed && info.read_only);
}

static void test_names(void)
{
    enum { SORTING = 9 };
    static const char *const sorting[SORTING] = { "a-b", "ab", "a b", "a!", "B", "b", "é", "z", "a/b" };
    static const char *const missing[] = { "A.TXT", "a.TXT", ".hidden", "folder/.hidden", "on",
                                           "one1", "sorting/A", "sorting/a.", "sorting/~",
                                           "sorting/\x01", "sorting/\xff", "folder/nothing/a",
                                           "one\n", "a:b", "folder\\inside.txt" };
    char path[40];

    CHECK(tree_has(v, "A.txt", "capital") && tree_has(v, "a.txt", "small"));
    for (size_t i = 0; i < SORTING; i++) {
        snprintf(path, sizeof path, "sorting/%s", sorting[i]);
        CHECK(tree_has(v, path, sorting[i]));
    }
    CHECK(tree_is(v, "sorting/a", FILE_FOLDER));
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++)
        CHECK(tree_look(v, missing[i]) == ERROR_FILE_NOT_FOUND);
    for (unsigned n = 0; n < MANY; n++) {
        snprintf(path, sizeof path, "many/file%u.txt", n);
        CHECK(tree_look(v, path) == OK);
    }
    CHECK(tree_look(v, "many/file1000.txt") == ERROR_FILE_NOT_FOUND);

    File *file;
    CHECK(tree_open(v, "folder/inside.txt", OPEN_READ, &file) == OK);
    CHECK(resource_is_named(file, "inside.txt") && file_close(file) == OK);
    CHECK(tree_open(v, NAME_255, OPEN_READ, &file) == OK);
    CHECK(resource_is_named(file, NAME_255) && file_close(file) == OK);

    /* A list gives each name once. The last of `sorting` isn't one, but its folder "a" is. */
    unsigned times[SORTING] = { 0 }, count = 0;
    char name[NAME_SIZE];
    FileInfo info;
    Folder *folder;

    CHECK(tree_open_folder(v, "sorting", &folder) == OK);
    while (folder_next(folder, name, &info) == OK && name[0]) {
        count++;
        for (size_t i = 0; i < SORTING; i++)
            if (strcmp(name, i == SORTING - 1 ? "a" : sorting[i]) == 0)
                times[i]++;
    }
    folder_close(folder);
    CHECK(count == SORTING);
    for (size_t i = 0; i < SORTING; i++)
        CHECK(times[i] == 1);
}

static void test_sizes(void)
{
    static const TreeContent files[] = {
        { "4095.bin", FILE_ORDINARY, .size = 4095 },
        { "4096.bin", FILE_ORDINARY, .size = 4096 },
        { "4097.bin", FILE_ORDINARY, .size = 4097 },
        { "300000.bin", FILE_ORDINARY, .size = LARGE },
    };

    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++)
        tree_test_file(v, &files[i]);
}

/* Each call that would change something. */
static void test_read_only(void)
{
    static const FileChanges changes = { .set_read_only = true, .set_changed = true };
    static const unsigned writing[] = { OPEN_WRITE, OPEN_WRITE | OPEN_CREATE,
                                        OPEN_WRITE | OPEN_NEW, OPEN_WRITE | OPEN_EMPTY };
    FileInfo before, after;
    size_t written = 1;
    File *file;

    CHECK(tree_file_info(v, "a.txt", &before) == OK);
    for (size_t i = 0; i < sizeof writing / sizeof writing[0]; i++) {
        CHECK(tree_try_open(v, "a.txt", writing[i]) == ERROR_FILE_READ_ONLY);
        CHECK(tree_try_open(v, "new", writing[i]) == ERROR_FILE_READ_ONLY);
    }
    CHECK(tree_open(v, "a.txt", OPEN_READ, &file) == OK);
    CHECK(file_write(file, 0, "x", 1, &written) == ERROR_FILE_READ_ONLY && written == 0);
    CHECK(file_append(file, "x", 1, &written) == ERROR_FILE_READ_ONLY && written == 0);
    CHECK(file_set_size(file, 0) == ERROR_FILE_READ_ONLY);
    CHECK(file_replace(file, "x", 1) == ERROR_FILE_READ_ONLY && resource_is_named(file, "a.txt"));
    CHECK(file_flush(file) == OK && file_close(file) == OK);
    CHECK(tree_change(v, "a.txt", &changes) == ERROR_FILE_READ_ONLY);
    CHECK(tree_create_folder(v, "new") == ERROR_FILE_READ_ONLY);
    CHECK(tree_create_link(v, "new", "a.txt") == ERROR_FILE_READ_ONLY);
    CHECK(tree_remove(v, "a.txt") == ERROR_FILE_READ_ONLY);
    CHECK(tree_remove(v, "folder/nothing") == ERROR_FILE_READ_ONLY);
    CHECK(tree_rename(v, "a.txt", "new") == ERROR_FILE_READ_ONLY);

    CHECK(tree_look(v, "new") == ERROR_FILE_NOT_FOUND && tree_has(v, "a.txt", "small"));
    CHECK(tree_file_info(v, "a.txt", &after) == OK && after.changed == before.changed &&
          after.size == before.size);
    CHECK(tree_is(v, "folder/nothing", FILE_FOLDER));

    CHECK(read_value("size") > LARGE);
}

static void test_platform(void)
{
    size_t size = (size_t)read_value("size");
    char magic[4], last[2];
    uint32_t table_crc;

    CHECK(platform_rom_read(0, magic, 4) == OK && memcmp(magic, "2ROM", 4) == 0);
    CHECK(platform_rom_read(60, &table_crc, 4) == OK && table_crc == ROM_TABLE_CRC);
    CHECK(platform_rom_read(size - 1, last, 1) == OK);
    CHECK(platform_rom_read(0, magic, 0) == OK);
}

/* Only for the log: how fast the image is read, in calls of several sizes. */
static void measure_reading(void)
{
    static const size_t pieces[] = { 4096, 65536, LARGE };
    uint8_t *data = malloc(LARGE);
    File *file;
    size_t got;

    CHECK(tree_open(v, "300000.bin", OPEN_READ, &file) == OK);
    for (size_t i = 0; i < sizeof pieces / sizeof pieces[0]; i++) {
        uint64_t start = time_now_us();

        for (size_t at = 0; at < LARGE; at += got)
            CHECK(file_read(file, at, data + at, pieces[i], &got) == OK && got > 0);
        uint64_t took = time_now_us() - start;
        CHECK(tree_bytes_are_right(data, 0, LARGE));
        log_info("test", "%u bytes in calls of %u: %u us", LARGE, (unsigned)pieces[i],
                 (unsigned)took);
    }
    CHECK(file_close(file) == OK);
    free(data);
}

/* ---- Several threads ---- */

#define READERS 4

typedef struct {
    Thread *starter;
    File *file; /* the same one for all */
    unsigned seed;
    atomic_bool done;
} Reader;

static void read_pieces(void *arg)
{
    enum { PIECE = 5000 };
    Reader *r = arg;
    uint8_t *data = malloc(PIECE);
    unsigned random = r->seed;
    FileInfo info;
    size_t got;

    for (int i = 0; i < 300; i++) {
        random = random * 1103515245 + 12345;
        size_t position = (random >> 8) % (LARGE + 100);
        size_t size = (random >> 4) % PIECE;
        size_t left = position < LARGE ? LARGE - position : 0;

        CHECK(file_read(r->file, position, data, size, &got) == OK);
        CHECK(got == (size < left ? size : left) && tree_bytes_are_right(data, position, got));
        CHECK(tree_file_info(v, "folder/deeper/deepest.txt", &info) == OK && info.size == 40);
    }
    free(data);
    atomic_store(&r->done, true);
    thread_wake(r->starter);
}

static void test_threads(void)
{
    static Reader readers[READERS];
    File *file;

    CHECK(tree_open(v, "300000.bin", OPEN_READ, &file) == OK);
    for (unsigned i = 0; i < READERS; i++) {
        readers[i] = (Reader){ .starter = thread_self(), .file = file, .seed = i + 1 };
        CHECK(thread_create("reader", read_pieces, &readers[i], 8192, PRIORITY_NORMAL) != NULL);
    }
    for (unsigned i = 0; i < READERS; i++)
        while (!atomic_load(&readers[i].done))
            thread_sleep(FOREVER);
    CHECK(file_close(file) == OK);
}

static unsigned count_files(const char *path)
{
    char name[NAME_SIZE];
    unsigned count = 0;
    FileInfo info;
    Folder *folder;

    CHECK(tree_open_folder(v, path, &folder) == OK);
    while (folder_next(folder, name, &info) == OK && name[0])
        count++;
    folder_close(folder);
    return count;
}

static void test_verify(void)
{
    char answer[64], expected[64];
    Part *part = part_find("rom");
    PartStatus status;
    PartCounts counts;

    /* 1000 in many, and all the others, with the libraries and the programs. */
    CHECK(read_value("files") == TREE_CONTENTS + MANY + MORE + 12 + count_files("programs") +
                                     count_files("sounds") + count_files("lib") + count_files("lib/iconv") +
                                     count_files("bin"));
    snprintf(expected, sizeof expected, "%u files, all good", (unsigned)read_value("files"));
    CHECK(part_action_run(part, part_action_find(part, "verify"), NULL, 0, answer,
                          sizeof answer) == OK);
    CHECK(strcmp(answer, expected) == 0);
    part_status(part, &status);
    part_counts(part, &counts);
    CHECK(status.phase == PART_WORKING && counts.errors == 0);
}

void kernel_main(void)
{
    static ResourceFiles resources;
    uint64_t start = time_now_us();

    resolver_init();
    rom_init();
    log_info("test", "rom_init: %u us", (unsigned)(time_now_us() - start));
    v = resource_files(&resources, "/rom", NULL);
    tree_test_reading(v, MORE);
    test_dates();
    test_names();
    test_sizes();
    test_read_only();
    test_platform();
    measure_reading();
    test_threads();
    test_verify();
    test_end();
}

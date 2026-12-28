/* What only the volume in memory has: its names, its memory and its limit. */
#include "ramdisk.h"

#include "log.h"
#include "part.h"
#include "resolver.h"
#include "resource-files.h"
#include "volume.h" /* the tests' own, beside this file */

#define PIECE 4096
#define MB (1024 * 1024)

static Volume *v;

static uint64_t read_value(const char *name)
{
    ValueData data = { 0 };
    PartValue value;

    CHECK(part_value_find(part_find("ramdisk"), name, &value));
    CHECK(part_value_read(&value, &data) == OK);
    return data.unsigned_number;
}

static void set_keep_free(size_t bytes)
{
    ValueData data = { .type = VALUE_UNSIGNED, .unsigned_number = bytes };
    PartValue value;

    CHECK(part_value_find(part_find("ramdisk"), "keep_free", &value));
    CHECK(part_value_change(&value, &data) == OK);
}

static size_t free_memory(void)
{
    return mem_free_size();
}

static File *open_new(const char *path)
{
    File *file;

    CHECK(volume_open(v, path, OPEN_WRITE | OPEN_NEW, &file) == OK);
    return file;
}

/* So that new memory isn't zeros by chance. */
static void dirty_memory(void)
{
    enum { BLOCKS = 100 };
    void *blocks[BLOCKS];

    for (int i = 0; i < BLOCKS; i++) {
        blocks[i] = mem_alloc(PIECE);
        if (blocks[i])
            memset(blocks[i], 0xa5, PIECE);
    }
    for (int i = 0; i < BLOCKS; i++)
        mem_free(blocks[i]);
}

static bool all_zeros(File *file, size_t position, size_t end)
{
    uint8_t data[512];
    size_t got;

    for (; position < end; position += got) {
        size_t size = end - position < sizeof data ? end - position : sizeof data;

        if (file_read(file, position, data, size, &got) != OK || got != size)
            return false;
        for (size_t i = 0; i < size; i++)
            if (data[i])
                return false;
    }
    return true;
}

/* ---- Names ---- */

static void test_names(void)
{
    static const char *const good[] = { "a:b", "a*b?", "a\\b", "\"<>|", "a.", "a ", "...", " ",
                                        "a\nb\x01\x7f", "\xf4\x8f\xbf\xbf" };
    static const char *const bad[] = { "a\xff", "\x80", "\xc3", "\xc0\xaf", "\xe0\x80\x80",
                                       "\xed\xa0\x80", "\xf0\x80\x80\x80", "\xf4\x90\x80\x80",
                                       "\xe3\x81", "folder\xc3/a" };
    char longest[FILE_NAME_SIZE] = "";
    uint64_t size;

    volume_put(v, "A.txt", "1");
    volume_put(v, "a.txt", "2");
    CHECK(volume_has(v, "A.txt", "1") && volume_has(v, "a.txt", "2"));
    CHECK(volume_rename(v, "a.txt", "A.TXT") == OK && volume_has(v, "A.txt", "1"));
    CHECK(volume_look(v, "a.txt") == ERROR_FILE_NOT_FOUND);
    CHECK(volume_remove(v, "A.txt") == OK && volume_remove(v, "A.TXT") == OK);

    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        volume_put(v, good[i], good[i]);
        CHECK(volume_has(v, good[i], good[i]));
        CHECK(volume_count(v, "", good[i], &size) == 1 && size == strlen(good[i]));
        CHECK(volume_remove(v, good[i]) == OK);
    }
    volume_put(v, "file", "");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        volume_test_bad_name(v, "file", bad[i]);

    /* As on a card, an emoji counts as two. */
    for (int i = 0; i < 127; i++)
        strcat(longest, "😀");
    strcat(longest, "a");
    volume_put(v, longest, "x");
    CHECK(volume_count(v, "", longest, &size) == 2 && size == 1);
    CHECK(volume_remove(v, longest) == OK);
    strcat(longest, "a");
    volume_test_bad_name(v, "file", longest);
    CHECK(volume_remove(v, "file") == OK);
}

/* ---- Pieces ---- */

static void test_sizes(void)
{
    static const size_t sizes[] = { 1, PIECE - 1, PIECE, PIECE + 1, 5 * PIECE, 300 * PIECE + 7 };

    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        size_t size = sizes[i], got, written, pieces = (size + PIECE - 1) / PIECE;
        uint8_t *data = malloc(size), *read = malloc(size + 1);
        File *file = open_new("sizes");

        for (size_t n = 0; n < size; n++)
            data[n] = volume_byte(n);
        CHECK(file_write(file, 0, data, size, &written) == OK && written == size);
        CHECK(read_value("used") == pieces * PIECE && read_value("files") == 1);
        CHECK(file_read(file, 0, read, size + 1, &got) == OK && got == size &&
              memcmp(read, data, size) == 0);

        /* The same, little by little. */
        CHECK(file_set_size(file, 0) == OK && read_value("used") == 0);
        for (size_t at = 0; at < size; at += written) {
            size_t part = size - at < 1000 ? size - at : 1000;

            CHECK(file_append(file, data + at, part, &written) == OK && written == part);
            if (written != part)
                break;
        }
        CHECK(read_value("used") == pieces * PIECE);
        CHECK(file_read(file, 0, read, size + 1, &got) == OK && got == size &&
              memcmp(read, data, size) == 0);
        CHECK(file_close(file) == OK && volume_remove(v, "sizes") == OK);
        CHECK(read_value("used") == 0 && read_value("files") == 0);
        free(data);
        free(read);
    }
}

static void test_zeros(void)
{
    uint8_t data[1000];
    size_t written;
    File *file = open_new("zeros");

    memset(data, 0xff, sizeof data);
    dirty_memory();
    CHECK(file_set_size(file, 20 * PIECE + 5) == OK && all_zeros(file, 0, 20 * PIECE + 5));
    for (size_t at = 0; at < 20 * PIECE; at += sizeof data)
        CHECK(file_write(file, at, data, sizeof data, &written) == OK);

    CHECK(file_set_size(file, 10) == OK); /* what was cut doesn't come back */
    CHECK(read_value("used") == PIECE);
    dirty_memory();
    CHECK(file_set_size(file, 3 * PIECE) == OK && all_zeros(file, 10, 3 * PIECE));
    CHECK(file_set_size(file, 10) == OK);
    dirty_memory();
    CHECK(file_write(file, 5 * PIECE + 100, "x", 1, &written) == OK && written == 1);
    CHECK(all_zeros(file, 10, 5 * PIECE + 100));
    CHECK(file_close(file) == OK && volume_remove(v, "zeros") == OK);
}

static void test_too_big(void)
{
    size_t written;
    File *file = open_new("big");

    CHECK(file_write(file, UINT64_MAX, "xy", 2, &written) == ERROR_FILE_TOO_BIG && written == 0);
    if (SIZE_MAX < UINT64_MAX)
        CHECK(file_set_size(file, (uint64_t)SIZE_MAX + 1) == ERROR_FILE_TOO_BIG);
    CHECK(file_set_size(file, SIZE_MAX) == ERROR_FILE_NO_SPACE);
    CHECK(volume_reads(file, ""));
    CHECK(file_close(file) == OK && volume_remove(v, "big") == OK);
}

/* ---- Memory that comes back ---- */

static void test_memory(void)
{
    size_t before = free_memory(), written;
    char path[40];
    File *file, *other;
    Folder *folder;

    CHECK(volume_create_folder(v, "memory") == OK);
    for (int i = 0; i < 1000; i++) {
        snprintf(path, sizeof path, "memory/%d", i);
        volume_put(v, path, path);
    }
    CHECK(read_value("files") == 1001 && read_value("used") == 1000 * PIECE);
    for (int i = 0; i < 1000; i++) {
        snprintf(path, sizeof path, "memory/%d", i);
        CHECK(volume_remove(v, path) == OK);
    }
    CHECK(volume_create_link(v, "memory/link", "x") == OK);
    CHECK(volume_rename(v, "memory/link", "memory/another") == OK);
    CHECK(volume_remove(v, "memory/another") == OK);
    CHECK(volume_remove(v, "memory") == OK);
    CHECK(free_memory() == before && read_value("used") == 0);

    /* Removed or replaced while open: with the last user. */
    file = open_new("removed");
    CHECK(file_set_size(file, 100 * PIECE) == OK);
    CHECK(volume_open(v, "removed", OPEN_READ, &other) == OK);
    CHECK(volume_remove(v, "removed") == OK && read_value("files") == 0);
    CHECK(file_append(file, "x", 1, &written) == OK && read_value("used") == 101 * PIECE);
    CHECK(file_close(file) == OK && read_value("used") == 101 * PIECE);
    CHECK(file_close(other) == OK && read_value("used") == 0 && free_memory() == before);

    file = open_new("replaced");
    CHECK(file_set_size(file, PIECE) == OK);
    volume_put(v, "new", "");
    CHECK(volume_rename(v, "new", "replaced") == OK && read_value("used") == PIECE);
    CHECK(file_close(file) == OK && read_value("used") == 0);
    CHECK(volume_remove(v, "replaced") == OK);

    CHECK(volume_create_folder(v, "folder") == OK);
    CHECK(volume_open_folder(v, "folder", &folder) == OK && volume_remove(v, "folder") == OK);
    folder_close(folder);
    CHECK(free_memory() == before);
}

/* ---- Lists ---- */

#define COUNT 40

typedef struct {
    Names names; /* first: list gives it back */
    int seen[COUNT];
    int given;
} Listing;

/* After the fifth name, each odd one is removed, each multiple of 4 gets another name, and new ones
 * come from outside. */
static void change_list(void)
{
    char path[40], to[40];

    for (int i = 1; i < COUNT; i += 2) {
        snprintf(path, sizeof path, "list/%d", i);
        CHECK(volume_remove(v, path) == OK);
    }
    for (int i = 0; i < COUNT; i += 4) {
        snprintf(path, sizeof path, "list/%d", i);
        snprintf(to, sizeof to, "list/%d renamed", i);
        CHECK(volume_rename(v, path, to) == OK);
    }
    CHECK(volume_rename(v, "outside/old", "list/100") == OK);
    volume_put(v, "list/101", "");
}

static Error count_name(Names *names, const char *name, const Details *details)
{
    Listing *l = (Listing *)names;
    int n;

    CHECK(details->type == RESOURCE_FILE);
    if (sscanf(name, "%d", &n) == 1 && n >= 0 && n < COUNT)
        l->seen[n]++;
    if (++l->given == 5)
        change_list();
    return OK;
}

static Error remove_name(Names *names, const char *name, const Details *details)
{
    char path[40];

    (void)names, (void)details;
    snprintf(path, sizeof path, "list/%.30s", name);
    CHECK(volume_remove(v, path) == OK);
    return OK;
}

static Error stop_there(Names *names, const char *name, const Details *details)
{
    (void)names, (void)name, (void)details;
    return ERROR_GONE;
}

/* What changes a folder while it is listed. */
static void test_list(void)
{
    Listing listing = { .names.add = count_name };
    Names removing = { remove_name }, stopping = { stop_there };
    OpenResource *open;
    Resource *list;
    char path[40];

    CHECK(volume_create_folder(v, "list") == OK && volume_create_folder(v, "outside") == OK);
    volume_put(v, "outside/old", ""); /* older than all those of the list */
    for (int i = 0; i < COUNT; i++) {
        snprintf(path, sizeof path, "list/%d", i);
        volume_put(v, path, "");
    }
    CHECK(resolver_open("/tmp/list", OPEN_READ, &open) == OK);
    CHECK(resolver_begin(open, &list) == OK);
    CHECK(list->list(list, "", &listing.names) == OK);
    for (int i = 0; i < COUNT; i++)
        CHECK(listing.seen[i] == (i % 2 == 0 || i < 5)); /* the first five came before */
    CHECK(listing.given == COUNT / 2 + 2 + 2); /* also 1 and 3, and the two new ones */
    CHECK(list->list(list, "", &stopping) == ERROR_GONE);
    CHECK(list->list(list, "", &removing) == OK);
    resolver_end(open);
    resolver_close(open);
    CHECK(volume_remove(v, "list") == OK && volume_remove(v, "outside") == OK);
}

/* ---- The folder as a database ---- */

static Resource *folder; /* /tmp/db, while its tests run */

static bool text_is(const char *key, const char *expected)
{
    char text[40];
    DbValue value = { .text = text, .text_size = sizeof text };

    return folder->get(folder, key, &value) == OK && value.type == DB_TEXT &&
           strcmp(text, expected) == 0 && value.text_size == strlen(expected) + 1;
}

static DbChange set_text(const char *key, const char *text)
{
    return (DbChange){ .action = DB_SET, .key = key,
                       .value = { .type = DB_TEXT, .text = (char *)text } };
}

static DbChange set_empty(const char *key)
{
    return (DbChange){ .action = DB_SET, .key = key, .value.type = DB_OBJECT };
}

static DbChange set_bool(const char *key, bool boolean)
{
    return (DbChange){ .action = DB_SET, .key = key,
                       .value = { .type = DB_BOOL, .boolean = boolean } };
}

#define UPDATE(...) folder->update(folder, (DbChange[]){ __VA_ARGS__, { 0 } })

static void test_values(void)
{
    char small[3] = "";
    DbValue value = { .text = small, .text_size = sizeof small };

    volume_put(v, "db/a~b", "12345");
    CHECK(text_is("a~0b/type", "file") && text_is("link/type", "link") && text_is("link/to", "x"));
    CHECK(folder->get(folder, "a~0b/size", &value) == OK && value.type == DB_INT &&
          value.integer == 5);
    CHECK(folder->get(folder, "a~0b", &value) == OK && value.type == DB_OBJECT);
    CHECK(folder->get(folder, "none", &value) == ERROR_NOT_FOUND);
    CHECK(folder->get(folder, "a~0b/to", &value) == ERROR_NOT_FOUND);
    CHECK(folder->get(folder, "link/size", &value) == ERROR_NOT_FOUND);
    CHECK(folder->get(folder, "a~0b/size/x", &value) == ERROR_NOT_FOUND);
    CHECK(folder->get(folder, "a~b", &value) == ERROR_FILE_BAD_NAME);
    /* A text that doesn't fit says how much it needs. */
    value.text_size = sizeof small;
    CHECK(folder->get(folder, "link/type", &value) == ERROR_BAD_REQUEST && value.text_size == 5);

    CHECK(UPDATE(set_text("a~0b/date", "2024-02-29T23:59:58.25Z")) == OK);
    CHECK(text_is("a~0b/date", "2024-02-29T23:59:58.250000Z"));
    CHECK(UPDATE(set_text("a~0b/date", "2023-02-29T00:00:00Z")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("a~0b/date", "yesterday")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("a~0b/size", "1")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_text("a~0b/executable", "true")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_bool("none/executable", true)) == ERROR_FILE_NOT_FOUND);
}

/* What several changes together do, and that one bad change leaves all as it was. */
static void test_updates(void)
{
    DbValue value = { 0 };

    CHECK(UPDATE(set_empty("new"), set_text("new/type", "folder"), set_empty("other"),
                 set_text("other/to", "/sd"), set_text("other/type", "link"),
                 set_bool("a~0b/executable", true), set_bool("a~0b/read_only", true)) == OK);
    CHECK(text_is("new/type", "folder") && text_is("other/to", "/sd"));
    CHECK(folder->get(folder, "a~0b/executable", &value) == OK && value.boolean);
    CHECK(folder->get(folder, "a~0b/read_only", &value) == OK && value.boolean);

    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, set_text("other/size", "1")) ==
          ERROR_BAD_REQUEST);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, { .action = DB_REMOVE, .key = "none" }) ==
          ERROR_FILE_NOT_FOUND);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, { .action = DB_REMOVE, .key = "a~0b" }) ==
          ERROR_FILE_READ_ONLY);
    CHECK(text_is("new/type", "folder"));

    CHECK(UPDATE(set_empty("new"), set_text("new/type", "folder")) == ERROR_FILE_EXISTS);
    CHECK(UPDATE(set_empty("x")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "link")) == ERROR_BAD_REQUEST);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "file")) == ERROR_NOT_SUPPORTED);

    /* A removed name can be used again, and what was created can be moved. */
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "new" }, set_empty("new"),
                 set_text("new/type", "link"), set_text("new/to", "y"),
                 { .action = DB_MOVE, .key = "new", .to = folder, .new_key = "moved" }) == OK);
    CHECK(text_is("moved/to", "y") && folder->get(folder, "new", &value) == ERROR_NOT_FOUND);
    CHECK(UPDATE({ .action = DB_MOVE, .key = "moved", .to = folder, .new_key = "other" }) ==
          ERROR_FILE_EXISTS);
    CHECK(UPDATE({ .action = DB_MOVE, .key = "moved", .to = folder, .new_key = "other",
                   .replace = true }) == OK && text_is("other/to", "y"));
}

static void test_database(void)
{
    OpenResource *open;

    CHECK(volume_create_folder(v, "db") == OK && volume_create_link(v, "db/link", "x") == OK);
    CHECK(resolver_open("/tmp/db", OPEN_READ, &open) == OK && resolver_begin(open, &folder) == OK);
    test_values();
    test_updates();
    CHECK(UPDATE(set_bool("a~0b/read_only", false)) == OK);
    CHECK(UPDATE({ .action = DB_REMOVE, .key = "a~0b" }, { .action = DB_REMOVE, .key = "other" },
                 { .action = DB_REMOVE, .key = "link" }) == OK);

    /* A folder that was removed while open has nothing, and takes nothing. */
    CHECK(volume_remove(v, "db") == OK);
    CHECK(UPDATE(set_empty("x"), set_text("x/type", "folder")) == ERROR_FILE_NOT_FOUND);
    resolver_end(open);
    resolver_close(open);
}

/* ---- The limit ---- */

static void test_limit(void)
{
    const size_t room = 50 * PIECE;
    uint8_t *data = malloc(2 * room);
    FileInfo before;
    size_t written;
    File *file = open_new("limit"), *other;
    size_t was = (size_t)read_value("keep_free");

    CHECK(was == 2 * MB);
    memset(data, 1, 2 * room);
    CHECK(file_append(file, data, 10, &written) == OK);
    set_keep_free(free_memory() - room);
    uint64_t left = ramdisk_free();
    CHECK(left <= room && left > room - PIECE);

    /* A gap, or a size, that doesn't fit changes nothing. */
    CHECK(file_write(file, 2 * room, "x", 1, &written) == ERROR_FILE_NO_SPACE && written == 0);
    CHECK(file_set_size(file, 2 * room) == ERROR_FILE_NO_SPACE);
    CHECK(file_info(file, &before) == OK && before.size == 10 && read_value("used") == PIECE);

    /* What fits stays, and memory is left as asked. */
    CHECK(file_append(file, data, 2 * room, &written) == ERROR_FILE_NO_SPACE);
    CHECK(written > room - 3 * PIECE && written < room + PIECE);
    CHECK(file_info(file, &before) == OK && before.size == 10 + written);
    CHECK(free_memory() >= read_value("keep_free"));
    CHECK(file_append(file, "x", 1, &written) == ERROR_FILE_NO_SPACE && written == 0);
    CHECK(file_write(file, 0, data, 100, &written) == OK && written == 100); /* no new memory */

    set_keep_free(free_memory());
    CHECK(ramdisk_free() == 0);
    CHECK(volume_create_folder(v, "folder") == ERROR_FILE_NO_SPACE);
    CHECK(volume_create_link(v, "link", "x") == ERROR_FILE_NO_SPACE);
    CHECK(volume_open(v, "new", OPEN_WRITE | OPEN_CREATE, &other) == ERROR_FILE_NO_SPACE);
    CHECK(volume_look(v, "new") == ERROR_FILE_NOT_FOUND);
    CHECK(volume_rename(v, "limit", "renamed") == OK); /* no limit for a name */

    CHECK(file_close(file) == OK && volume_remove(v, "renamed") == OK);
    volume_put(v, "new", "it works again");
    CHECK(volume_has(v, "new", "it works again") && volume_remove(v, "new") == OK);
    set_keep_free(was);
    free(data);
}

/* ---- Several threads ---- */

#define WORKERS 4

typedef struct {
    int number;
    atomic_bool done;
} Worker;

static void work(void *arg)
{
    Worker *w = arg;
    char folder[20], path[40], moved[40], text[40];
    uint64_t size;

    snprintf(folder, sizeof folder, "worker%d", w->number);
    CHECK(volume_create_folder(v, folder) == OK);
    for (int i = 0; i < 100; i++) {
        snprintf(path, sizeof path, "%s/%d", folder, i % 7);
        snprintf(moved, sizeof moved, "%s's", folder);
        snprintf(text, sizeof text, "worker %d wrote %d", w->number, i);
        volume_put(v, path, text);
        CHECK(volume_has(v, path, text));
        CHECK(volume_rename(v, path, moved) == OK && volume_has(v, moved, text));
        CHECK(volume_try_folder(v, "") == OK && volume_count(v, folder, "", &size) == 0);
        CHECK(volume_remove(v, moved) == OK);
    }
    CHECK(volume_remove(v, folder) == OK);
    atomic_store(&w->done, true);
}

static void test_threads(void)
{
    static Worker workers[WORKERS];

    for (int i = 0; i < WORKERS; i++) {
        workers[i].number = i;
        CHECK(thread_create("worker", work, &workers[i], 16384, PRIORITY_NORMAL) != NULL);
    }
    for (int i = 0; i < WORKERS; i++)
        while (!atomic_load(&workers[i].done))
            thread_sleep(1);
    CHECK(read_value("files") == 0 && read_value("used") == 0);
}

/* ---- Speed ---- */

/* For the log only: how long 1 MB takes, and how much of it is mem_free_size. */
static void measure(void)
{
    uint8_t *data = malloc(PIECE);
    uint64_t start, writing, reading, looking = 0;
    File *file = open_new("speed");
    size_t done;

    memset(data, 1, PIECE);
    start = time_now_us();
    for (size_t at = 0; at < MB; at += PIECE)
        CHECK(file_append(file, data, PIECE, &done) == OK);
    writing = time_now_us() - start;
    start = time_now_us();
    for (size_t at = 0; at < MB; at += PIECE)
        CHECK(file_read(file, at, data, PIECE, &done) == OK && done == PIECE);
    reading = time_now_us() - start;
    CHECK(file_set_size(file, 0) == OK);
    for (size_t at = 0; at < MB; at += PIECE) { /* as many blocks each time as in the writing */
        start = time_now_us();
        free_memory();
        looking += time_now_us() - start;
        CHECK(file_append(file, data, PIECE, &done) == OK);
    }
    log_info("test", "1 MB: written in %u us, %u of them in mem_free_size; read in %u us",
             (unsigned)writing, (unsigned)looking, (unsigned)reading);
    CHECK(file_close(file) == OK && volume_remove(v, "speed") == OK);
    free(data);
}

void kernel_main(void)
{
    static ResourceFiles resources;

    resolver_init();
    ramdisk_init();
    v = resource_files(&resources, "/tmp", ramdisk_free);
    test_names();
    test_sizes();
    test_zeros();
    test_too_big();
    test_memory();
    test_list();
    test_database();
    test_limit();
    measure();
    test_threads(); /* last: the memory of a thread may come back later */
    test_end();
}

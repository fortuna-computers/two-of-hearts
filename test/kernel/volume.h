/* The tests of volume.h that any Volume must pass, whoever implements it. The test puts
 * volume_content in the volume by its own means, and then calls volume_test_reading. */
#ifndef TEST_VOLUME_H
#define TEST_VOLUME_H

#include <stdlib.h>

#include "test.h"
#include "volume.h"

/* Files in the folder "many", named "file0.txt" and so on; each has its number. */
#define MANY 1000

#define TEN "0123456789"
#define FIFTY TEN TEN TEN TEN TEN
#define NAME_255 FIFTY FIFTY FIFTY FIFTY FIFTY "abcde"
#define WIDE_5 "あいうえお" /* 3 bytes each, the most in 16 bits */
#define WIDE_51 WIDE_5 WIDE_5 WIDE_5 WIDE_5 WIDE_5 WIDE_5 WIDE_5 WIDE_5 WIDE_5 WIDE_5 "か"
#define WIDE_255 WIDE_51 WIDE_51 WIDE_51 WIDE_51 WIDE_51

typedef struct {
    const char *path;
    FileType type;
    size_t size;        /* of an ordinary file; its bytes are volume_byte */
    const char *target; /* of a link */
    bool executable, read_only;
} VolumeContent;

/* Folders come before what they have. */
static const VolumeContent volume_content[] = {
    { "empty.txt", FILE_ORDINARY, .size = 0 },
    { "one", FILE_ORDINARY, .size = 1 },
    { "sector.bin", FILE_ORDINARY, .size = 512 },
    { "sector and one.bin", FILE_ORDINARY, .size = 513 },
    { "large.bin", FILE_ORDINARY, .size = 100000 },
    { "program", FILE_ORDINARY, .size = 700, .executable = true },
    { "kept.txt", FILE_ORDINARY, .size = 20, .read_only = true },
    { "Ação é ñ.txt", FILE_ORDINARY, .size = 30 },
    { "😀.txt", FILE_ORDINARY, .size = 31 },
    { NAME_255, FILE_ORDINARY, .size = 32 },
    { WIDE_255, FILE_ORDINARY, .size = 33 },
    { "folder", .type = FILE_FOLDER },
    { "folder/nothing", .type = FILE_FOLDER },
    { "folder/inside.txt", FILE_ORDINARY, .size = 600 },
    { "folder/deeper", .type = FILE_FOLDER },
    { "folder/deeper/deepest.txt", FILE_ORDINARY, .size = 40 },
    { "link", FILE_LINK, .target = "folder/inside.txt" },
    { "folder/link up", FILE_LINK, .target = "../folder" },
    { "link to nothing", FILE_LINK, .target = "/ação/none" },
    { "many", .type = FILE_FOLDER },
};
#define VOLUME_CONTENTS (sizeof volume_content / sizeof volume_content[0])

static inline uint8_t volume_byte(size_t position)
{
    return (uint8_t)(position * 7 + position / 512 + position / 65536);
}

static inline bool volume_bytes_are_right(const uint8_t *data, size_t position, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (data[i] != volume_byte(position + i))
            return false;
    return true;
}

static inline Error volume_try_open(Volume *v, const char *path, unsigned how)
{
    File *file;
    Error e = volume_open(v, path, how, &file);

    CHECK((e == OK) == (file != NULL));
    if (e == OK)
        CHECK(file_close(file) == OK);
    return e;
}

static inline Error volume_try_folder(Volume *v, const char *path)
{
    Folder *folder;
    Error e = volume_open_folder(v, path, &folder);

    CHECK((e == OK) == (folder != NULL));
    if (e == OK)
        folder_close(folder);
    return e;
}

static inline void volume_test_file(Volume *v, const VolumeContent *c)
{
    static const size_t pieces[] = { 1, 7, 511, 512, 513, 5000 };
    uint8_t *data = malloc(c->size + 10);
    FileInfo by_path, by_file;
    File *file;
    size_t got;

    CHECK(volume_open(v, c->path, OPEN_READ, &file) == OK);
    if (!file) {
        free(data);
        return;
    }
    CHECK(volume_file_info(v, c->path, &by_path) == OK && file_info(file, &by_file) == OK);
    CHECK(by_file.type == FILE_ORDINARY && by_file.size == c->size &&
          by_file.executable == c->executable && by_file.read_only == c->read_only);
    CHECK(by_file.id == by_path.id && by_file.id != 0 && by_file.changed == by_path.changed);

    CHECK(file_read(file, 0, data, c->size + 10, &got) == OK && got == c->size);
    CHECK(volume_bytes_are_right(data, 0, got));
    CHECK(file_read(file, 0, data, c->size, &got) == OK && got == c->size);
    CHECK(file_read(file, 0, data, 0, &got) == OK && got == 0);
    CHECK(file_read(file, c->size, data, 10, &got) == OK && got == 0);
    CHECK(file_read(file, c->size + 1, data, 10, &got) == OK && got == 0);
    CHECK(file_read(file, UINT64_MAX, data, 10, &got) == OK && got == 0);
    for (size_t i = 0; i < sizeof pieces / sizeof pieces[0]; i++) {
        size_t position = 0;

        if (c->size / pieces[i] > 1000)
            continue;
        do {
            CHECK(file_read(file, position, data, pieces[i], &got) == OK);
            CHECK(volume_bytes_are_right(data, position, got));
            position += got;
        } while (got == pieces[i]);
        CHECK(position == c->size);
        while (position > 0) { /* backwards too */
            position -= position < pieces[i] ? position : pieces[i];
            CHECK(file_read(file, position, data, pieces[i], &got) == OK && got > 0);
            CHECK(volume_bytes_are_right(data, position, got));
        }
    }
    CHECK(file_close(file) == OK);
    CHECK(volume_try_folder(v, c->path) == ERROR_FILE_NOT_FOLDER);
    free(data);
}

static inline void volume_test_content(Volume *v)
{
    for (size_t i = 0; i < VOLUME_CONTENTS; i++) {
        const VolumeContent *c = &volume_content[i];
        char target[1024] = "unchanged";
        FileInfo info;

        CHECK(volume_file_info(v, c->path, &info) == OK && info.type == c->type && info.id != 0);
        if (c->type == FILE_ORDINARY) {
            volume_test_file(v, c);
            CHECK(volume_read_link(v, c->path, target, sizeof target) == ERROR_BAD_REQUEST);
        } else if (c->type == FILE_FOLDER) {
            CHECK(info.size == 0 && !info.executable);
            CHECK(volume_try_open(v, c->path, OPEN_READ) == ERROR_FILE_IS_FOLDER);
            CHECK(volume_try_folder(v, c->path) == OK);
            CHECK(volume_read_link(v, c->path, target, sizeof target) == ERROR_BAD_REQUEST);
        } else {
            size_t size = strlen(c->target);

            CHECK(info.size == size);
            CHECK(volume_read_link(v, c->path, target, size) == ERROR_BAD_REQUEST);
            CHECK(volume_read_link(v, c->path, target, size + 1) == OK);
            CHECK(strcmp(target, c->target) == 0);
            CHECK(volume_try_open(v, c->path, OPEN_READ) == ERROR_FILE_IS_LINK);
            CHECK(volume_try_folder(v, c->path) == ERROR_FILE_IS_LINK);
        }
        /* Two different ones never have the same id. */
        for (size_t j = 0; j < i; j++) {
            FileInfo other;
            CHECK(volume_file_info(v, volume_content[j].path, &other) == OK &&
                  other.id != info.id);
        }
    }
}

static inline void volume_test_paths(Volume *v)
{
    static const char *const missing[] = { "none", "folder/none", "none/one", "folder/none/one",
                                           "one.", "one ", "folder./inside.txt" };
    static const char *const bad[] = { ".",          "..",         "folder/..", "folder/./link up",
                                       "/one",       "one/",       "/",         "folder//inside.txt",
                                       "folder\\inside.txt", "one\n", "on\x01", "a:b", "a*", "a?",
                                       NAME_255 "f" };
    FileInfo info;
    char target[1024];

    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        CHECK(volume_file_info(v, missing[i], &info) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_open(v, missing[i], OPEN_READ) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_try_folder(v, missing[i]) == ERROR_FILE_NOT_FOUND);
        CHECK(volume_read_link(v, missing[i], target, sizeof target) == ERROR_FILE_NOT_FOUND);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(volume_file_info(v, bad[i], &info) == ERROR_FILE_BAD_NAME);
        CHECK(volume_try_open(v, bad[i], OPEN_READ) == ERROR_FILE_BAD_NAME);
        CHECK(volume_try_folder(v, bad[i]) == ERROR_FILE_BAD_NAME);
        CHECK(volume_read_link(v, bad[i], target, sizeof target) == ERROR_FILE_BAD_NAME);
    }

    /* In the middle: a file, a link to a folder, and one below another. */
    CHECK(volume_try_open(v, "one/two", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(volume_file_info(v, "folder/inside.txt/a/b", &info) == ERROR_FILE_NOT_FOLDER);
    CHECK(volume_file_info(v, "folder/link up/inside.txt", &info) == ERROR_FILE_IS_LINK);
    CHECK(volume_try_open(v, "link/a", OPEN_READ) == ERROR_FILE_IS_LINK);
    CHECK(volume_try_folder(v, "folder/link up/a/b") == ERROR_FILE_IS_LINK);
    CHECK(volume_read_link(v, "folder/link up/link up", target, sizeof target) ==
          ERROR_FILE_IS_LINK);

    CHECK(volume_file_info(v, "", &info) == OK && info.type == FILE_FOLDER && info.id != 0);
    CHECK(volume_try_open(v, "", OPEN_READ) == ERROR_FILE_IS_FOLDER);

    CHECK(volume_try_open(v, "one", OPEN_CREATE) == ERROR_BAD_REQUEST);
    CHECK(volume_try_open(v, "one", OPEN_NEW) == ERROR_BAD_REQUEST);
    CHECK(volume_try_open(v, "one", OPEN_EMPTY) == ERROR_BAD_REQUEST);
    CHECK(volume_try_open(v, "one", 16 | OPEN_WRITE) == ERROR_BAD_REQUEST);
}

/* Lists a folder and checks that it has what volume_content says, and `more` other things. */
static inline void volume_test_list(Volume *v, const char *path, unsigned more)
{
    size_t length = strlen(path), prefix = length ? length + 1 : 0;
    unsigned expected = more, found = 0, known = 0;
    static char name[FILE_NAME_SIZE];
    FileInfo info, same;
    Folder *folder;

    for (size_t i = 0; i < VOLUME_CONTENTS; i++) {
        const char *p = volume_content[i].path;
        if ((!length || (strncmp(p, path, length) == 0 && p[length] == '/')) &&
            !strchr(p + prefix, '/'))
            expected++;
    }
    CHECK(volume_open_folder(v, path, &folder) == OK);
    if (!folder)
        return;
    while (folder_next(folder, name, &info) == OK && name[0]) {
        found++;
        CHECK(info.id == 0);
        for (size_t i = 0; i < VOLUME_CONTENTS; i++) {
            const VolumeContent *c = &volume_content[i];

            if (strncmp(c->path, path, length) != 0 || strlen(c->path) <= prefix ||
                (length && c->path[length] != '/') || strcmp(c->path + prefix, name) != 0)
                continue;
            known++;
            CHECK(volume_file_info(v, c->path, &same) == OK);
            CHECK(info.type == same.type && info.size == same.size &&
                  info.changed == same.changed && info.executable == same.executable &&
                  info.read_only == same.read_only);
        }
    }
    CHECK(found == expected && known == expected - more);
    CHECK(folder_next(folder, name, &info) == OK && !name[0]);
    folder_close(folder);
}

static inline void volume_test_many(Volume *v)
{
    static bool seen[MANY];
    char name[FILE_NAME_SIZE], path[40], text[8];
    FileInfo info;
    Folder *folder;
    unsigned count = 0;

    memset(seen, 0, sizeof seen);
    CHECK(volume_open_folder(v, "many", &folder) == OK);
    if (!folder)
        return;
    while (folder_next(folder, name, &info) == OK && name[0]) {
        unsigned n = MANY;

        CHECK(sscanf(name, "file%u.txt", &n) == 1 && n < MANY && !seen[n]);
        if (n < MANY)
            seen[n] = true;
        count++;
    }
    folder_close(folder);
    CHECK(count == MANY);
    for (unsigned n = 0; n < MANY; n += 99) {
        File *file;
        size_t got = 0;

        snprintf(path, sizeof path, "many/file%u.txt", n);
        snprintf(text, sizeof text, "%u", n);
        CHECK(volume_open(v, path, OPEN_READ, &file) == OK);
        if (!file)
            continue;
        CHECK(file_read(file, 0, name, sizeof name, &got) == OK && got == strlen(text) &&
              memcmp(name, text, got) == 0);
        CHECK(file_close(file) == OK);
    }
}

/* more: things in the main folder that aren't in volume_content. */
static inline void volume_test_reading(Volume *v, unsigned more)
{
    volume_test_content(v);
    volume_test_paths(v);
    volume_test_list(v, "", more);
    volume_test_list(v, "folder", 0);
    volume_test_list(v, "folder/deeper", 0);
    volume_test_list(v, "folder/nothing", 0);
    volume_test_many(v);
}

#endif

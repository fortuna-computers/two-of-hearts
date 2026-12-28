/* The tests of tree.h that any FileTree must pass, whoever implements it.
 * Reading: the test puts tree_content in the tree by its own means or with
 * tree_put_content, and then calls tree_test_reading, or only parts of it.
 * A test whose files come from a folder of Linux, or are kept in one, defines TREE_FROM_LINUX
 * before including this.
 * Writing: tree_test_opening, _writing, _replacing, _names, _changes and _full, in any order, each
 * once on one tree. They leave a few files.
 * Files that are open: tree_test_open_files and, if several threads may call the tree,
 * tree_test_appends.
 * Only for cards, whose names have more rules: tree_test_card_paths, which only reads, and
 * tree_test_card_names. */
#ifndef FILE_TESTS_H
#define FILE_TESTS_H

#include <stdlib.h>

#include "test.h"
#include "fs/tree.h"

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
    size_t size;        /* of an ordinary file; its bytes are tree_byte */
    const char *target; /* of a link */
    bool executable, read_only;
} TreeContent;

/* Folders come before what they have. */
static const TreeContent tree_content[] = {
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
#ifndef TREE_FROM_LINUX /* whose names have at most 255 bytes */
    { WIDE_255, FILE_ORDINARY, .size = 33 },
#endif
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
#define TREE_CONTENTS (sizeof tree_content / sizeof tree_content[0])

static inline uint8_t tree_byte(size_t position)
{
    return (uint8_t)(position * 7 + position / 512 + position / 65536);
}

static inline bool tree_bytes_are_right(const uint8_t *data, size_t position, size_t size)
{
    for (size_t i = 0; i < size; i++)
        if (data[i] != tree_byte(position + i))
            return false;
    return true;
}

/* At the end, in one turn, as the resolver will do it for programs. */
static inline Error file_append(File *file, const void *from, size_t size, size_t *written)
{
    static atomic_flag turn = ATOMIC_FLAG_INIT;
    FileInfo info;

    *written = 0;
    while (atomic_flag_test_and_set(&turn))
        thread_sleep(1);
    Error e = file_info(file, &info);
    if (e == OK)
        e = file_write(file, info.size, from, size, written);
    atomic_flag_clear(&turn);
    return e;
}

/* Buffers are never static: the Nano has no room for them. */
static inline Error tree_try_open(FileTree *v, const char *path, unsigned how)
{
    File *file;
    Error e = tree_open(v, path, how, &file);

    CHECK((e == OK) == (file != NULL));
    if (e == OK)
        CHECK(file_close(file) == OK);
    return e;
}

static inline Error tree_try_folder(FileTree *v, const char *path)
{
    Folder *folder;
    Error e = tree_open_folder(v, path, &folder);

    CHECK((e == OK) == (folder != NULL));
    if (e == OK)
        folder_close(folder);
    return e;
}

static inline void tree_test_file(FileTree *v, const TreeContent *c)
{
    static const size_t pieces[] = { 1, 7, 511, 512, 513, 5000 };
    uint8_t *data = malloc(c->size + 10);
    FileInfo by_path, by_file;
    TreeInfo tree;
    File *file;
    size_t got;

    CHECK(tree_open(v, c->path, OPEN_READ, &file) == OK);
    if (!file) {
        free(data);
        return;
    }
    CHECK(tree_file_info(v, c->path, &by_path) == OK && file_info(file, &by_file) == OK);
    CHECK(by_file.type == FILE_ORDINARY && by_file.size == c->size &&
          by_file.executable == c->executable);
    CHECK(tree_info(v, &tree) == OK);
    CHECK(by_file.read_only == (c->read_only || tree.read_only));
    CHECK(by_file.id == by_path.id && by_file.id != 0 && by_file.changed == by_path.changed);

    CHECK(file_read(file, 0, data, c->size + 10, &got) == OK && got == c->size);
    CHECK(tree_bytes_are_right(data, 0, got));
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
            CHECK(tree_bytes_are_right(data, position, got));
            position += got;
        } while (got == pieces[i]);
        CHECK(position == c->size);
        while (position > 0) { /* backwards too */
            position -= position < pieces[i] ? position : pieces[i];
            CHECK(file_read(file, position, data, pieces[i], &got) == OK && got > 0);
            CHECK(tree_bytes_are_right(data, position, got));
        }
    }
    CHECK(file_close(file) == OK);
    CHECK(tree_try_folder(v, c->path) == ERROR_FILE_NOT_FOLDER);
    free(data);
}

static inline void tree_test_content(FileTree *v)
{
    for (size_t i = 0; i < TREE_CONTENTS; i++) {
        const TreeContent *c = &tree_content[i];
        char target[1024] = "unchanged";
        FileInfo info;

        CHECK(tree_file_info(v, c->path, &info) == OK && info.type == c->type && info.id != 0);
        if (c->type == FILE_ORDINARY) {
            tree_test_file(v, c);
            CHECK(tree_read_link(v, c->path, target, sizeof target) == ERROR_BAD_REQUEST);
        } else if (c->type == FILE_FOLDER) {
            CHECK(info.size == 0 && !info.executable);
            CHECK(tree_try_open(v, c->path, OPEN_READ) == ERROR_FILE_IS_FOLDER);
            CHECK(tree_try_folder(v, c->path) == OK);
            CHECK(tree_read_link(v, c->path, target, sizeof target) == ERROR_BAD_REQUEST);
        } else {
            size_t size = strlen(c->target);

            CHECK(info.size == size);
            CHECK(tree_read_link(v, c->path, target, size) == ERROR_BAD_REQUEST);
            CHECK(tree_read_link(v, c->path, target, size + 1) == OK);
            CHECK(strcmp(target, c->target) == 0);
            CHECK(tree_try_open(v, c->path, OPEN_READ) == ERROR_FILE_IS_LINK);
            CHECK(tree_try_folder(v, c->path) == ERROR_FILE_IS_LINK);
        }
        /* While one is open, no other has its id. */
        File *file = NULL;
        if (c->type == FILE_ORDINARY)
            CHECK(tree_open(v, c->path, OPEN_READ, &file) == OK && file_info(file, &info) == OK);
        for (size_t j = 0; file && j < TREE_CONTENTS; j++) {
            FileInfo other;
            CHECK(tree_file_info(v, tree_content[j].path, &other) == OK &&
                  (other.id == info.id) == (j == i));
        }
        if (file)
            CHECK(file_close(file) == OK);
    }
}

static inline void tree_test_paths(FileTree *v)
{
    static const char *const missing[] = { "none", "folder/none", "none/one", "folder/none/one",
                                           "one.", "one ", "folder./inside.txt" };
    static const char *const bad[] = { ".",          "..",         "folder/..", "folder/./link up",
                                       "/one",       "one/",       "/",         "folder//inside.txt",
                                       NAME_255 "f" };
    FileInfo info;
    char target[1024];

    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        CHECK(tree_file_info(v, missing[i], &info) == ERROR_FILE_NOT_FOUND);
        CHECK(tree_try_open(v, missing[i], OPEN_READ) == ERROR_FILE_NOT_FOUND);
        CHECK(tree_try_folder(v, missing[i]) == ERROR_FILE_NOT_FOUND);
        CHECK(tree_read_link(v, missing[i], target, sizeof target) == ERROR_FILE_NOT_FOUND);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(tree_file_info(v, bad[i], &info) == ERROR_FILE_BAD_NAME);
        CHECK(tree_try_open(v, bad[i], OPEN_READ) == ERROR_FILE_BAD_NAME);
        CHECK(tree_try_folder(v, bad[i]) == ERROR_FILE_BAD_NAME);
        CHECK(tree_read_link(v, bad[i], target, sizeof target) == ERROR_FILE_BAD_NAME);
    }

    /* In the middle: a file, a link to a folder, and one below another. */
    CHECK(tree_try_open(v, "one/two", OPEN_READ) == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_file_info(v, "folder/inside.txt/a/b", &info) == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_file_info(v, "folder/link up/inside.txt", &info) == ERROR_FILE_IS_LINK);
    CHECK(tree_try_open(v, "link/a", OPEN_READ) == ERROR_FILE_IS_LINK);
    CHECK(tree_try_folder(v, "folder/link up/a/b") == ERROR_FILE_IS_LINK);
    CHECK(tree_read_link(v, "folder/link up/link up", target, sizeof target) ==
          ERROR_FILE_IS_LINK);

    CHECK(tree_file_info(v, "", &info) == OK && info.type == FILE_FOLDER && info.id != 0);
    CHECK(tree_try_open(v, "", OPEN_READ) == ERROR_FILE_IS_FOLDER);

    CHECK(tree_try_open(v, "one", OPEN_CREATE) == ERROR_BAD_REQUEST);
    CHECK(tree_try_open(v, "one", OPEN_NEW) == ERROR_BAD_REQUEST);
    CHECK(tree_try_open(v, "one", OPEN_EMPTY) == ERROR_BAD_REQUEST);
    CHECK(tree_try_open(v, "one", 16 | OPEN_WRITE) == ERROR_BAD_REQUEST);
}

/* What a name can't have on a card. */
static inline void tree_test_card_paths(FileTree *v)
{
    static const char *const bad[] = { "folder\\inside.txt", "one\n", "on\x01", "a:b", "a*", "a?" };
    char target[1024];
    FileInfo info;

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(tree_file_info(v, bad[i], &info) == ERROR_FILE_BAD_NAME);
        CHECK(tree_try_open(v, bad[i], OPEN_READ) == ERROR_FILE_BAD_NAME);
        CHECK(tree_try_folder(v, bad[i]) == ERROR_FILE_BAD_NAME);
        CHECK(tree_read_link(v, bad[i], target, sizeof target) == ERROR_FILE_BAD_NAME);
    }
}

/* Lists a folder and checks that it has what tree_content says, and `more` other things. */
static inline void tree_test_list(FileTree *v, const char *path, unsigned more)
{
    size_t length = strlen(path), prefix = length ? length + 1 : 0;
    unsigned expected = more, found = 0, known = 0;
    static char name[NAME_SIZE];
    FileInfo info, same;
    Folder *folder;

    for (size_t i = 0; i < TREE_CONTENTS; i++) {
        const char *p = tree_content[i].path;
        if ((!length || (strncmp(p, path, length) == 0 && p[length] == '/')) &&
            !strchr(p + prefix, '/'))
            expected++;
    }
    CHECK(tree_open_folder(v, path, &folder) == OK);
    if (!folder)
        return;
    while (folder_next(folder, name, &info) == OK && name[0]) {
        found++;
        CHECK(info.id == 0);
        for (size_t i = 0; i < TREE_CONTENTS; i++) {
            const TreeContent *c = &tree_content[i];

            if (strncmp(c->path, path, length) != 0 || strlen(c->path) <= prefix ||
                (length && c->path[length] != '/') || strcmp(c->path + prefix, name) != 0)
                continue;
            known++;
            CHECK(tree_file_info(v, c->path, &same) == OK);
            CHECK(info.type == same.type && info.size == same.size &&
                  info.changed == same.changed && info.executable == same.executable &&
                  info.read_only == same.read_only);
        }
    }
    CHECK(found == expected && known == expected - more);
    CHECK(folder_next(folder, name, &info) == OK && !name[0]);
    folder_close(folder);
}

static inline void tree_test_many(FileTree *v)
{
    static bool seen[MANY];
    char name[NAME_SIZE], path[40], text[8];
    FileInfo info;
    Folder *folder;
    unsigned count = 0;

    memset(seen, 0, sizeof seen);
    CHECK(tree_open_folder(v, "many", &folder) == OK);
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
        CHECK(tree_open(v, path, OPEN_READ, &file) == OK);
        if (!file)
            continue;
        CHECK(file_read(file, 0, name, sizeof name, &got) == OK && got == strlen(text) &&
              memcmp(name, text, got) == 0);
        CHECK(file_close(file) == OK);
    }
}

/* more: things in the main folder that aren't in tree_content. */
static inline void tree_test_reading(FileTree *v, unsigned more)
{
    tree_test_content(v);
    tree_test_paths(v);
    tree_test_list(v, "", more);
    tree_test_list(v, "folder", 0);
    tree_test_list(v, "folder/deeper", 0);
    tree_test_list(v, "folder/nothing", 0);
    tree_test_many(v);
}

/* ---- Writing ---- */

static inline void tree_put(FileTree *v, const char *path, const char *text)
{
    File *file;
    size_t written;

    CHECK(tree_open(v, path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) == OK);
    if (!file)
        return;
    CHECK(file_write(file, 0, text, strlen(text), &written) == OK && written == strlen(text));
    CHECK(file_close(file) == OK);
}

/* tree_content, for a tree that can write. "many" stays empty. */
static inline void tree_put_content(FileTree *v)
{
    const size_t size = 100000;
    uint8_t *data = mem_alloc(size); /* the board has no room for a static one */
    static const FileChanges executable = { .set_executable = true, .executable = true };
    static const FileChanges read_only = { .set_read_only = true, .read_only = true };
    size_t written;
    File *file;

    CHECK(data != NULL);
    for (size_t i = 0; i < size; i++)
        data[i] = tree_byte(i);
    for (size_t i = 0; i < TREE_CONTENTS; i++) {
        const TreeContent *c = &tree_content[i];

        if (c->type == FILE_FOLDER) {
            CHECK(tree_create_folder(v, c->path) == OK);
        } else if (c->type == FILE_LINK) {
            CHECK(tree_create_link(v, c->path, c->target) == OK);
        } else {
            CHECK(tree_open(v, c->path, OPEN_WRITE | OPEN_NEW, &file) == OK);
            CHECK(file_write(file, 0, data, c->size, &written) == OK && written == c->size);
            CHECK(file_close(file) == OK);
        }
        if (c->executable)
            CHECK(tree_change(v, c->path, &executable) == OK);
        if (c->read_only)
            CHECK(tree_change(v, c->path, &read_only) == OK);
    }
    mem_free(data);
}

static inline bool tree_has(FileTree *v, const char *path, const char *text)
{
    char data[200];
    size_t got = 0;
    File *file;
    Error e;

    if (tree_open(v, path, OPEN_READ, &file) != OK)
        return false;
    e = file_read(file, 0, data, sizeof data, &got);
    CHECK(file_close(file) == OK);
    return e == OK && got == strlen(text) && memcmp(data, text, got) == 0;
}

static inline Error tree_look(FileTree *v, const char *path)
{
    FileInfo info;

    return tree_file_info(v, path, &info);
}

static inline bool tree_is(FileTree *v, const char *path, FileType type)
{
    FileInfo info;

    return tree_file_info(v, path, &info) == OK && info.type == type;
}

/* Nothing can be created with this name. `file` is there. */
static inline void tree_test_bad_name(FileTree *v, const char *file, const char *bad)
{
    Error expected = *bad ? ERROR_FILE_BAD_NAME : ERROR_FILE_EXISTS;

    CHECK(tree_try_open(v, bad, OPEN_WRITE | OPEN_NEW) == expected);
    CHECK(tree_create_folder(v, bad) == expected);
    CHECK(tree_create_link(v, bad, "x") == expected);
    CHECK(tree_rename(v, file, bad) == (*bad ? ERROR_FILE_BAD_NAME : ERROR_BAD_REQUEST));
}

static inline void tree_test_card_names(FileTree *v)
{
    static const char *const bad[] = { "a.", "a ", "a..", " ", "a:b", "a*b", "a?", "a\"", "a<",
                                       "a>", "a|", "a\\b", "a\n", "a\x7f", "card/a." };

    CHECK(tree_create_folder(v, "card") == OK);
    tree_put(v, "card/a", "a");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        tree_test_bad_name(v, "card/a", bad[i]);
    CHECK(tree_has(v, "card/a", "a"));
    CHECK(tree_remove(v, "card/a") == OK && tree_remove(v, "card") == OK);
}

static inline void tree_test_opening(FileTree *v)
{
    static const char *const bad[] = { "..", ".", "/a", "a/", "", NAME_255 "f", WIDE_255 "f" };
    enum { NEW = OPEN_WRITE | OPEN_NEW, CREATE = OPEN_WRITE | OPEN_CREATE,
           EMPTY = OPEN_WRITE | OPEN_EMPTY };
    FileInfo before, info;
    File *file;
    size_t written;

    CHECK(tree_create_folder(v, "opening") == OK);
    CHECK(tree_create_folder(v, "opening") == ERROR_FILE_EXISTS);
    CHECK(tree_try_open(v, "opening/a", OPEN_WRITE) == ERROR_FILE_NOT_FOUND);
    CHECK(tree_try_open(v, "opening/a", EMPTY) == ERROR_FILE_NOT_FOUND);
    CHECK(tree_open(v, "opening/a", NEW, &file) == OK);
    CHECK(file_info(file, &before) == OK && before.type == FILE_ORDINARY && before.size == 0 &&
          !before.executable && !before.read_only && before.id != 0);
    CHECK(file_write(file, 0, "hello", 5, &written) == OK && written == 5);
    CHECK(file_info(file, &info) == OK && info.size == 5 && info.id == before.id);
    CHECK(file_flush(file) == OK);
    CHECK(tree_file_info(v, "opening/a", &before) == OK && before.size == 5 &&
          before.id == info.id && before.changed == info.changed);
    CHECK(file_close(file) == OK);

    CHECK(tree_try_open(v, "opening/a", NEW) == ERROR_FILE_EXISTS);
    CHECK(tree_try_open(v, "opening/a", CREATE) == OK && tree_has(v, "opening/a", "hello"));
    CHECK(tree_try_open(v, "opening/a", OPEN_WRITE) == OK && tree_has(v, "opening/a", "hello"));
    CHECK(tree_try_open(v, "opening/a", CREATE | EMPTY) == OK && tree_has(v, "opening/a", ""));
    CHECK(tree_try_open(v, "opening/b", CREATE) == OK && tree_has(v, "opening/b", ""));

    CHECK(tree_try_open(v, "opening", OPEN_WRITE) == ERROR_FILE_IS_FOLDER);
    CHECK(tree_try_open(v, "opening", CREATE) == ERROR_FILE_IS_FOLDER);
    CHECK(tree_try_open(v, "opening", NEW) == ERROR_FILE_EXISTS);
    CHECK(tree_try_open(v, "opening/a/b", CREATE) == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_try_open(v, "opening/none/b", CREATE) == ERROR_FILE_NOT_FOUND);
    CHECK(tree_create_folder(v, "opening/a/b") == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_create_folder(v, "opening/none/b") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_create_link(v, "opening/none/b", "x") == ERROR_FILE_NOT_FOUND);

    CHECK(tree_create_link(v, "opening/link", "a") == OK);
    CHECK(tree_try_open(v, "opening/link", OPEN_WRITE) == ERROR_FILE_IS_LINK);
    CHECK(tree_try_open(v, "opening/link", CREATE | EMPTY) == ERROR_FILE_IS_LINK);
    CHECK(tree_try_open(v, "opening/link", NEW) == ERROR_FILE_EXISTS);
    CHECK(tree_try_open(v, "opening/link/b", CREATE) == ERROR_FILE_IS_LINK);

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        tree_test_bad_name(v, "opening/a", bad[i]);
    tree_put(v, "opening/" NAME_255, "long");
#ifndef TREE_FROM_LINUX
    tree_put(v, "opening/" WIDE_255, "wide");
    CHECK(tree_has(v, "opening/" WIDE_255, "wide"));
#endif
    tree_put(v, "opening/ .a b.c", "odd");
    CHECK(tree_has(v, "opening/" NAME_255, "long"));
    CHECK(tree_has(v, "opening/ .a b.c", "odd"));

    /* Opened only for reading. */
    CHECK(tree_open(v, "opening/a", OPEN_READ, &file) == OK);
    CHECK(file_write(file, 0, "x", 1, &written) == ERROR_FILE_READ_ONLY && written == 0);
    CHECK(file_append(file, "x", 1, &written) == ERROR_FILE_READ_ONLY && written == 0);
    CHECK(file_set_size(file, 10) == ERROR_FILE_READ_ONLY);
    CHECK(file_flush(file) == OK && file_close(file) == OK);
    CHECK(tree_has(v, "opening/a", ""));
}

/* What a file must have, kept in memory too. */
typedef struct {
    char path[30];
    File *file;
    uint8_t *data;
    size_t size;
} VolumeCopy;
#define TREE_COPY_MAX 150000

static inline void tree_check_copy(VolumeCopy *c)
{
    uint8_t *data = malloc(c->size + 1);
    FileInfo info;
    size_t got;

    CHECK(file_info(c->file, &info) == OK && info.size == c->size);
    CHECK(file_read(c->file, 0, data, c->size + 1, &got) == OK && got == c->size &&
          memcmp(data, c->data, got) == 0);
    free(data);
}

static inline void tree_copy_write(VolumeCopy *c, size_t position, const uint8_t *from,
                                     size_t size)
{
    size_t written;

    CHECK(file_write(c->file, position, from, size, &written) == OK && written == size);
    if (!size)
        return;
    if (position > c->size)
        memset(c->data + c->size, 0, position - c->size);
    memcpy(c->data + position, from, size);
    if (position + size > c->size)
        c->size = position + size;
}

static inline void tree_copy_set_size(VolumeCopy *c, size_t size)
{
    CHECK(file_set_size(c->file, size) == OK);
    if (size > c->size)
        memset(c->data + c->size, 0, size - c->size);
    c->size = size;
}

static inline unsigned tree_random(void)
{
    static uint32_t state = 12345;

    state = state * 1664525 + 1013904223;
    return state >> 8;
}

/* Three files, so that their pieces mix on the card. */
static inline void tree_test_writing(FileTree *v)
{
    enum { SIZE = 20000 };
    uint8_t *data = malloc(SIZE);
    VolumeCopy copies[3];

    for (size_t i = 0; i < SIZE; i++)
        data[i] = (uint8_t)(tree_byte(i) | 1); /* never 0, to tell from a gap */
    for (int i = 0; i < 3; i++) {
        VolumeCopy *c = &copies[i];

        snprintf(c->path, sizeof c->path, "written%d", i);
        c->size = 0;
        c->data = malloc(TREE_COPY_MAX);
        CHECK(tree_open(v, c->path, OPEN_WRITE | OPEN_NEW, &c->file) == OK);
        if (!c->file)
            return;
        tree_copy_write(c, 700, data, 0); /* nothing: no gap either */
        tree_check_copy(c);
        tree_copy_write(c, 700, data, 300); /* a gap at the start */
        tree_copy_write(c, 0, data, 10);
        tree_copy_write(c, 500, data + 1, 100);
        tree_copy_write(c, 1000, data, 5000);
        tree_copy_write(c, 30000, data, 1); /* a long one */
        tree_check_copy(c);
        tree_copy_set_size(c, 30000);
        tree_copy_set_size(c, 512);
        tree_copy_set_size(c, 40000); /* what was cut doesn't come back */
        tree_check_copy(c);
        tree_copy_set_size(c, 0);
        tree_copy_set_size(c, 1);
        tree_check_copy(c);
    }
    for (int n = 0; n < 1500; n++) {
        VolumeCopy *c = &copies[tree_random() % 3];
        size_t size = tree_random() % (n % 4 ? 1500 : SIZE);
        size_t position = tree_random() % (c->size + 3000);
        const uint8_t *from = data + tree_random() % (SIZE - size);
        size_t written;

        switch (tree_random() % 8) {
        case 0:
        case 1:
        case 2:
            if (position + size <= TREE_COPY_MAX)
                tree_copy_write(c, position, from, size);
            break;
        case 3:
        case 4:
            if (c->size + size <= TREE_COPY_MAX) {
                CHECK(file_append(c->file, from, size, &written) == OK && written == size);
                memcpy(c->data + c->size, from, size);
                c->size += size;
            }
            break;
        case 5:
            tree_copy_set_size(c, position < TREE_COPY_MAX ? position : 0);
            break;
        case 6:
            CHECK(file_flush(c->file) == OK);
            break;
        case 7:
            CHECK(file_close(c->file) == OK);
            CHECK(tree_open(v, c->path, OPEN_WRITE, &c->file) == OK);
            if (!c->file)
                return;
        }
        tree_check_copy(c);
    }
    for (int i = 0; i < 3; i++) {
        tree_check_copy(&copies[i]);
        CHECK(file_close(copies[i].file) == OK);
        CHECK(tree_open(v, copies[i].path, OPEN_READ, &copies[i].file) == OK);
        tree_check_copy(&copies[i]);
        CHECK(file_close(copies[i].file) == OK);
        free(copies[i].data);
    }
    free(data);
}

/* Folders, links, removing and renaming. */
static inline void tree_test_names(FileTree *v)
{
    static const FileChanges protect = { .set_read_only = true, .read_only = true };
    static const FileChanges unprotect = { .set_read_only = true };
    char target[1025];
    FileInfo info;

    CHECK(tree_create_folder(v, "names") == OK && tree_create_folder(v, "names/one") == OK);
    CHECK(tree_create_folder(v, "names/one/two") == OK);
    CHECK(tree_is(v, "names/one/two", FILE_FOLDER));
    tree_put(v, "names/a", "a");
    tree_put(v, "names/one/b", "b");

    /* Links. */
    CHECK(tree_create_link(v, "names/link", "../ação") == OK);
    CHECK(tree_is(v, "names/link", FILE_LINK));
    CHECK(tree_read_link(v, "names/link", target, sizeof target) == OK &&
          strcmp(target, "../ação") == 0);
    CHECK(tree_create_link(v, "names/link", "x") == ERROR_FILE_EXISTS);
    CHECK(tree_create_link(v, "names/a", "x") == ERROR_FILE_EXISTS);
    CHECK(tree_create_folder(v, "names/link") == ERROR_FILE_EXISTS);
    CHECK(tree_create_link(v, "names/bad", "") == ERROR_BAD_REQUEST);
    CHECK(tree_create_link(v, "names/bad", "a\nb") == ERROR_BAD_REQUEST);
    memset(target, 'x', 1024);
    target[1024] = '\0';
    CHECK(tree_create_link(v, "names/bad", target) == ERROR_BAD_REQUEST);
    CHECK(tree_look(v, "names/bad") == ERROR_FILE_NOT_FOUND);
    target[1023] = '\0';
    CHECK(tree_create_link(v, "names/longest", target) == OK);
    CHECK(tree_file_info(v, "names/longest", &info) == OK && info.type == FILE_LINK &&
          info.size == 1023);

    /* Removing. */
    CHECK(tree_remove(v, "") == ERROR_BAD_REQUEST);
    CHECK(tree_remove(v, "names/none") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_remove(v, "names/a/b") == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_remove(v, "names/link/b") == ERROR_FILE_IS_LINK);
    CHECK(tree_remove(v, "names/one") == ERROR_FILE_NOT_EMPTY);
    CHECK(tree_remove(v, "names/one/two") == OK && tree_remove(v, "names/longest") == OK);
    CHECK(tree_look(v, "names/one/two") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_look(v, "names/longest") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_change(v, "names/a", &protect) == OK);
    CHECK(tree_remove(v, "names/a") == ERROR_FILE_READ_ONLY);
    CHECK(tree_try_open(v, "names/a", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(tree_try_open(v, "names/a", OPEN_WRITE | OPEN_EMPTY) == ERROR_FILE_READ_ONLY);
    CHECK(tree_rename(v, "names/one/b", "names/a") == ERROR_FILE_READ_ONLY);
    CHECK(tree_rename(v, "names/a", "names/kept") == OK); /* its name isn't protected */
    CHECK(tree_file_info(v, "names/kept", &info) == OK && info.read_only);
    CHECK(tree_change(v, "names/kept", &unprotect) == OK && tree_remove(v, "names/kept") == OK);

    /* Renaming. */
    tree_put(v, "names/a", "a");
    CHECK(tree_rename(v, "", "names/x") == ERROR_BAD_REQUEST);
    CHECK(tree_rename(v, "names/none", "names/x") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_rename(v, "names/a", "names/none/x") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_rename(v, "names/a", "names/one/b/x") == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_rename(v, "names/a", "names/link/x") == ERROR_FILE_IS_LINK);
    CHECK(tree_rename(v, "names/a", "names/a") == OK && tree_has(v, "names/a", "a"));
    CHECK(tree_rename(v, "names/a", "names/A longer name.text") == OK);
    CHECK(tree_look(v, "names/a") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_rename(v, "names/A longer name.text", "names/one/a") == OK);
    CHECK(tree_has(v, "names/one/a", "a"));
    CHECK(tree_rename(v, "names/one/a", "names/one/b") == OK); /* replaces */
    CHECK(tree_has(v, "names/one/b", "a") && tree_look(v, "names/one/a") != OK);
    CHECK(tree_rename(v, "names/link", "names/one/link") == OK);
    CHECK(tree_read_link(v, "names/one/link", target, sizeof target) == OK &&
          strcmp(target, "../ação") == 0);
    tree_put(v, "names/c", "c");
    CHECK(tree_rename(v, "names/c", "names/one/link") == OK); /* a file replaces a link */
    CHECK(tree_has(v, "names/one/link", "c"));

    CHECK(tree_create_folder(v, "names/empty") == OK);
    CHECK(tree_rename(v, "names/one/b", "names/empty") == ERROR_FILE_IS_FOLDER);
    CHECK(tree_rename(v, "names/empty", "names/one/b") == ERROR_FILE_NOT_FOLDER);
    CHECK(tree_rename(v, "names/empty", "names/one") == ERROR_FILE_NOT_EMPTY);
    CHECK(tree_rename(v, "names/one", "names/one/x") == ERROR_BAD_REQUEST);
    CHECK(tree_rename(v, "names", "names/one/x") == ERROR_BAD_REQUEST);
    CHECK(tree_rename(v, "names/one", "names") == ERROR_FILE_NOT_EMPTY);
    CHECK(tree_rename(v, "names/one", "names/empty") == OK); /* with what it has */
    CHECK(tree_has(v, "names/empty/b", "a") && tree_look(v, "names/one") != OK);
    CHECK(tree_rename(v, "names/empty", "moved") == OK); /* to another folder, and back */
    CHECK(tree_has(v, "moved/b", "a"));
    CHECK(tree_rename(v, "moved", "names/moved") == OK);
    CHECK(tree_has(v, "names/moved/b", "a") && tree_has(v, "names/moved/link", "c"));

    /* A folder that grows and gets empty again. */
    CHECK(tree_create_folder(v, "names/many") == OK);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < 300; i++) {
            char path[60];

            snprintf(path, sizeof path, "names/many/a file with a long name %d", i);
            if (pass == 0)
                tree_put(v, path, path);
            else
                CHECK(tree_has(v, path, path) && tree_remove(v, path) == OK);
        }
    CHECK(tree_remove(v, "names/many") == OK);
}

#define TREE_DATE (INT64_C(1709214358) * 1000000) /* 2024-02-29 13:45:58 */

/* tree_test_changed checks them, now or after mounting it again. */
static inline void tree_test_changed(FileTree *v)
{
    FileInfo info;

    CHECK(tree_file_info(v, "changes/file", &info) == OK && info.type == FILE_ORDINARY &&
          info.executable && info.read_only && info.changed == TREE_DATE && info.size == 4);
    CHECK(tree_file_info(v, "changes/folder", &info) == OK && info.type == FILE_FOLDER &&
          info.read_only && info.changed == TREE_DATE);
    CHECK(tree_file_info(v, "changes/link", &info) == OK && info.type == FILE_LINK &&
          info.changed == TREE_DATE);
    CHECK(tree_file_info(v, "changes/emptied", &info) == OK && info.type == FILE_ORDINARY &&
          info.executable && info.size == 0);
}

static inline void tree_test_changes(FileTree *v)
{
    static const FileChanges none = { .executable = true, .read_only = true, .changed = 5 };
    static const FileChanges date = { .set_changed = true, .changed = TREE_DATE };
    static const FileChanges executable = { .set_executable = true, .executable = true };
    static const FileChanges read_only = { .set_read_only = true, .read_only = true };
    FileInfo before, after;

    CHECK(tree_create_folder(v, "changes") == OK);
    CHECK(tree_create_folder(v, "changes/folder") == OK);
    CHECK(tree_create_link(v, "changes/link", "file") == OK);
    tree_put(v, "changes/file", "text");
    tree_put(v, "changes/emptied", "text");

    CHECK(tree_change(v, "", &date) == ERROR_BAD_REQUEST);
    CHECK(tree_change(v, "changes/none", &date) == ERROR_FILE_NOT_FOUND);
    CHECK(tree_change(v, "changes/folder", &executable) == ERROR_NOT_SUPPORTED);
    CHECK(tree_file_info(v, "changes/file", &before) == OK);
    CHECK(tree_change(v, "changes/file", &none) == OK);
    CHECK(tree_file_info(v, "changes/file", &after) == OK && !after.executable &&
          !after.read_only && after.changed == before.changed);

    CHECK(tree_change(v, "changes/emptied", &executable) == OK);
    CHECK(tree_try_open(v, "changes/emptied", OPEN_WRITE | OPEN_EMPTY) == OK);
    CHECK(tree_change(v, "changes/file", &executable) == OK);
    CHECK(tree_change(v, "changes/file", &read_only) == OK);
    CHECK(tree_change(v, "changes/file", &date) == OK); /* even if it is read-only */
    CHECK(tree_change(v, "changes/folder", &read_only) == OK);
    CHECK(tree_change(v, "changes/folder", &date) == OK);
    CHECK(tree_change(v, "changes/link", &date) == OK);
    tree_test_changed(v);
}

/* Does this open file have these bytes, tree_byte from `first` on? */
static inline bool tree_has_bytes(File *file, size_t first, size_t size)
{
    uint8_t *data = malloc(size + 1);
    size_t got = 0;
    FileInfo info;
    bool right = file_read(file, 0, data, size + 1, &got) == OK && got == size &&
                 tree_bytes_are_right(data, first, size) && file_info(file, &info) == OK &&
                 info.size == size;

    free(data);
    return right;
}

/* All the contents at once. */
static inline void tree_test_replacing(FileTree *v)
{
    static const size_t sizes[] = { 5, 70000, 3000, 512, 4096, 0, 1, 0, 20000 };
    static const FileChanges changes = { .set_changed = true, .changed = TREE_DATE,
                                         .set_executable = true, .executable = true };
    enum { MOST = 70100 };
    uint8_t *data = malloc(MOST);
    size_t written;
    FileInfo info;
    File *file;

    for (size_t i = 0; i < MOST; i++)
        data[i] = tree_byte(i);
    CHECK(tree_create_folder(v, "replacing") == OK);
    tree_put(v, "replacing/file", "text");
    CHECK(tree_change(v, "replacing/file", &changes) == OK);
    CHECK(tree_open(v, "replacing/file", OPEN_WRITE, &file) == OK);
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        CHECK(file_replace(file, data + i, sizes[i]) == OK && tree_has_bytes(file, i, sizes[i]));
        if (i % 2) /* also with a change that isn't saved yet */
            CHECK(file_append(file, "more", 4, &written) == OK && written == 4);
    }

    /* It goes on as any other file. */
    CHECK(file_replace(file, data, 1000) == OK);
    CHECK(file_append(file, data + 1000, 9000, &written) == OK && written == 9000);
    CHECK(tree_has_bytes(file, 0, 10000) && file_set_size(file, 600) == OK);
    CHECK(file_close(file) == OK);
    CHECK(tree_file_info(v, "replacing/file", &info) == OK && info.size == 600 &&
          info.executable && !info.read_only && info.changed != TREE_DATE);
    CHECK(tree_open(v, "replacing/file", OPEN_READ, &file) == OK && tree_has_bytes(file, 0, 600));
    CHECK(file_replace(file, data, 10) == ERROR_FILE_READ_ONLY && tree_has_bytes(file, 0, 600));
    CHECK(file_close(file) == OK);
    CHECK(tree_remove(v, "replacing/file") == OK && tree_remove(v, "replacing") == OK);
    free(data);
}

/* Fills the tree. More than 100 KB must be free. */
static inline void tree_test_full(FileTree *v)
{
    enum { SIZE = 50000 };
    uint8_t *data = malloc(SIZE), *read = malloc(SIZE);
    FileInfo before, after;
    TreeInfo tree;
    File *full, *other;
    size_t written, got;
    Error e = OK;
    unsigned folders = 0;
    char path[40];

    for (size_t i = 0; i < SIZE; i++)
        data[i] = (uint8_t)(tree_byte(i) | 1);
    CHECK(tree_create_folder(v, "full") == OK);
    CHECK(tree_open(v, "full/other", OPEN_WRITE | OPEN_NEW, &other) == OK);
    CHECK(file_write(other, 0, data, 700, &written) == OK);
    CHECK(tree_open(v, "full/large", OPEN_WRITE | OPEN_NEW, &full) == OK);
    CHECK(file_append(full, data, 10, &written) == OK && file_info(full, &before) == OK);

    /* A gap that doesn't fit: nothing changes. */
    CHECK(file_write(full, UINT64_C(1) << 31, "x", 1, &written) == ERROR_FILE_NO_SPACE &&
          written == 0);
    CHECK(tree_info(v, &tree) == OK && file_set_size(full, tree.size) == ERROR_FILE_NO_SPACE);
    CHECK(file_info(full, &after) == OK && after.size == before.size);

    while (e == OK) {
        CHECK(file_info(full, &before) == OK);
        e = file_append(full, data, SIZE, &written);
        CHECK(e == OK ? written == SIZE : e == ERROR_FILE_NO_SPACE);
    }
    /* What fitted stays. */
    CHECK(written < SIZE && file_info(full, &after) == OK &&
          after.size == before.size + written);
    CHECK(file_read(full, before.size, read, SIZE, &got) == OK && got == written &&
          memcmp(read, data, got) == 0);
    CHECK(file_append(full, data, 1, &written) == ERROR_FILE_NO_SPACE &&
          written == 0);
    CHECK(file_set_size(full, after.size + 100000) == ERROR_FILE_NO_SPACE);
    CHECK(file_write(other, 100000, data, 1, &written) == ERROR_FILE_NO_SPACE && written == 0);
    CHECK(file_info(other, &before) == OK && before.size == 700);
    CHECK(file_write(other, 100, data, 600, &written) == OK && written == 600); /* no new space */
    CHECK(file_flush(full) == OK && file_flush(other) == OK);

    /* The old contents and the new ones don't fit at once. */
    CHECK(file_info(other, &before) == OK);
    CHECK(file_replace(other, data, SIZE) == ERROR_FILE_NO_SPACE);
    CHECK(file_replace(other, data, 10) == ERROR_FILE_NO_SPACE);
    CHECK(file_info(other, &after) == OK && after.size == 700 && after.changed == before.changed);
    CHECK(file_read(other, 0, read, SIZE, &got) == OK && got == 700 &&
          memcmp(read, data, 100) == 0 && memcmp(read + 100, data, 600) == 0);

    do {
        snprintf(path, sizeof path, "full/folder%u", folders);
        e = tree_create_folder(v, path);
        if (e == OK)
            CHECK(tree_is(v, path, FILE_FOLDER));
    } while (e == OK && ++folders < 1000);
    CHECK(e == ERROR_FILE_NO_SPACE && tree_look(v, path) == ERROR_FILE_NOT_FOUND);
    e = tree_create_link(v, "full/link", "x");
    CHECK(e == ERROR_FILE_NO_SPACE && tree_look(v, "full/link") == ERROR_FILE_NOT_FOUND);
    CHECK(!tree_has(v, "full/large", ""));

    /* Space given back can be used, all of it. */
    CHECK(file_set_size(full, 10) == OK);
    CHECK(file_set_size(other, 100000) == OK);
    CHECK(file_read(other, 700, read, SIZE, &got) == OK && got == SIZE);
    for (size_t i = 0; i < got; i++)
        if (read[i] != 0) {
            CHECK(false);
            break;
        }
    CHECK(file_close(full) == OK && file_close(other) == OK);
    CHECK(tree_create_link(v, "full/link", "x") == OK);
    CHECK(tree_remove(v, "full/large") == OK && tree_remove(v, "full/other") == OK);
    free(data);
    free(read);
}

/* ---- Files that are open ---- */

/* Does this open file have this text? */
static inline bool tree_reads(File *file, const char *text)
{
    char data[200];
    size_t got = 0;
    FileInfo info;

    return file_read(file, 0, data, sizeof data, &got) == OK && got == strlen(text) &&
           memcmp(data, text, got) == 0 && file_info(file, &info) == OK && info.size == got;
}

static inline void tree_append(File *file, const char *text)
{
    size_t written;

    CHECK(file_append(file, text, strlen(text), &written) == OK && written == strlen(text));
}

/* How many things a list of this folder gives; `size` is of the one called `name`. */
static inline unsigned tree_count(FileTree *v, const char *path, const char *name, uint64_t *size)
{
    char found[NAME_SIZE]; /* not static: several threads may be here */
    unsigned count = 0;
    FileInfo info;
    Folder *folder;

    *size = UINT64_MAX;
    CHECK(tree_open_folder(v, path, &folder) == OK);
    if (!folder)
        return 0;
    while (folder_next(folder, found, &info) == OK && found[0]) {
        if (strcmp(found, name) == 0)
            *size = info.size;
        count++;
    }
    folder_close(folder);
    return count;
}

/* A reader, and then a writer of the same file. */
static inline void tree_test_two_users(FileTree *v)
{
    File *reader, *writer, *third;
    FileInfo info, by_path;
    uint64_t size;
    size_t written;

    tree_put(v, "open/two", "one");
    CHECK(tree_open(v, "open/two", OPEN_READ, &reader) == OK && tree_reads(reader, "one"));
    CHECK(tree_open(v, "open/two", OPEN_WRITE, &writer) == OK);
    tree_append(writer, " two");
    CHECK(tree_reads(reader, "one two") && tree_reads(writer, "one two"));
    CHECK(file_append(reader, "x", 1, &written) == ERROR_FILE_READ_ONLY && written == 0);
    CHECK(file_set_size(reader, 0) == ERROR_FILE_READ_ONLY);

    /* What isn't saved yet is seen by path and in a list. */
    CHECK(file_info(reader, &info) == OK && tree_file_info(v, "open/two", &by_path) == OK);
    CHECK(by_path.size == 7 && by_path.id == info.id && by_path.changed == info.changed);
    CHECK(tree_count(v, "open", "two", &size) == 1 && size == 7);

    CHECK(tree_open(v, "open/two", OPEN_WRITE | OPEN_CREATE, &third) == OK);
    CHECK(file_write(third, 0, "ONE", 3, &written) == OK && tree_reads(reader, "ONE two"));
    CHECK(tree_try_open(v, "open/two", OPEN_WRITE | OPEN_NEW) == ERROR_FILE_EXISTS);
    CHECK(file_close(writer) == OK && tree_reads(reader, "ONE two"));
    tree_append(third, "!");
    CHECK(tree_try_open(v, "open/two", OPEN_WRITE | OPEN_EMPTY) == OK);
    CHECK(tree_reads(reader, "") && tree_reads(third, ""));
    tree_append(third, "again");
    CHECK(file_close(third) == OK && tree_reads(reader, "again"));
    CHECK(file_close(reader) == OK && tree_has(v, "open/two", "again"));
    CHECK(tree_remove(v, "open/two") == OK);
}

static inline void tree_test_new_contents(FileTree *v)
{
    static const FileChanges protect = { .set_read_only = true, .read_only = true };
    static const FileChanges unprotect = { .set_read_only = true };
    File *reader, *writer, *other;
    FileInfo info;

    tree_put(v, "open/contents", "old");
    CHECK(tree_open(v, "open/contents", OPEN_READ, &reader) == OK && tree_reads(reader, "old"));
    CHECK(tree_open(v, "open/contents", OPEN_WRITE, &writer) == OK);
    CHECK(tree_open(v, "open/contents", OPEN_WRITE, &other) == OK);
    CHECK(file_replace(writer, "the new one", 11) == OK);
    CHECK(tree_reads(reader, "the new one") && tree_reads(other, "the new one"));
    CHECK(file_replace(reader, "x", 1) == ERROR_FILE_READ_ONLY);
    tree_append(other, "!");
    CHECK(file_replace(writer, "2", 1) == OK && tree_reads(other, "2"));
    CHECK(tree_has(v, "open/contents", "2"));

    /* The mark counts for who opens it later. */
    CHECK(tree_change(v, "open/contents", &protect) == OK);
    CHECK(file_replace(writer, "3", 1) == OK && tree_reads(reader, "3"));
    CHECK(tree_file_info(v, "open/contents", &info) == OK && info.read_only && info.size == 1);
    CHECK(tree_change(v, "open/contents", &unprotect) == OK);

    CHECK(tree_rename(v, "open/contents", "open/moved") == OK);
    CHECK(file_replace(writer, "moved", 5) == OK && tree_has(v, "open/moved", "moved"));
    CHECK(tree_look(v, "open/contents") == ERROR_FILE_NOT_FOUND);

    CHECK(tree_remove(v, "open/moved") == OK && file_replace(writer, "removed", 7) == OK);
    CHECK(tree_reads(reader, "removed") && tree_look(v, "open/moved") == ERROR_FILE_NOT_FOUND);
    CHECK(file_close(writer) == OK && file_close(other) == OK && file_close(reader) == OK);
    CHECK(tree_look(v, "open/moved") == ERROR_FILE_NOT_FOUND);
}

static inline void tree_test_removed_open(FileTree *v)
{
    File *reader, *writer, *other;
    uint64_t size;

    tree_put(v, "open/removed", "old");
    CHECK(tree_open(v, "open/removed", OPEN_WRITE, &writer) == OK);
    CHECK(tree_open(v, "open/removed", OPEN_READ, &reader) == OK);
    tree_append(writer, " one");
    CHECK(tree_remove(v, "open/removed") == OK);
    CHECK(tree_look(v, "open/removed") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_try_open(v, "open/removed", OPEN_READ) == ERROR_FILE_NOT_FOUND);
    CHECK(tree_count(v, "open", "removed", &size) == 0);
    tree_append(writer, " here");
    CHECK(tree_reads(reader, "old one here"));

    CHECK(tree_open(v, "open/removed", OPEN_WRITE | OPEN_NEW, &other) == OK);
    tree_append(other, "new");
    CHECK(tree_reads(reader, "old one here") && tree_has(v, "open/removed", "new"));
    CHECK(tree_remove(v, "open/removed") == OK); /* a second one, at the same time */
    CHECK(file_close(writer) == OK && tree_reads(reader, "old one here"));
    CHECK(tree_reads(other, "new") && file_close(other) == OK && file_close(reader) == OK);

    /* The folder of a file that was removed can go too. */
    CHECK(tree_create_folder(v, "open/folder") == OK);
    tree_put(v, "open/folder/file", "text");
    CHECK(tree_open(v, "open/folder/file", OPEN_READ, &reader) == OK);
    CHECK(tree_remove(v, "open/folder") == ERROR_FILE_NOT_EMPTY);
    CHECK(tree_remove(v, "open/folder/file") == OK && tree_remove(v, "open/folder") == OK);
    CHECK(tree_reads(reader, "text") && file_close(reader) == OK);
}

static inline void tree_test_renamed_open(FileTree *v)
{
    File *reader, *writer;
    FileInfo info, by_path;

    tree_put(v, "open/before", "a");
    CHECK(tree_open(v, "open/before", OPEN_READ, &reader) == OK);
    CHECK(tree_open(v, "open/before", OPEN_WRITE, &writer) == OK);
    tree_append(writer, "b");
    CHECK(tree_rename(v, "open/before", "open/after") == OK);
    tree_append(writer, "c");
    CHECK(tree_reads(reader, "abc") && tree_look(v, "open/before") == ERROR_FILE_NOT_FOUND);
    CHECK(file_info(reader, &info) == OK && tree_file_info(v, "open/after", &by_path) == OK &&
          info.id == by_path.id && by_path.size == 3);

    /* The folder too, with what is open deeper. */
    CHECK(tree_create_folder(v, "open/x") == OK && tree_create_folder(v, "open/x/y") == OK);
    CHECK(tree_rename(v, "open/after", "open/x/y/file") == OK);
    CHECK(tree_rename(v, "open/x", "open/a longer name") == OK);
    tree_append(writer, "d");
    CHECK(tree_rename(v, "open/a longer name/y", "open/y") == OK);
    tree_append(writer, "e");
    CHECK(tree_reads(reader, "abcde") && tree_has(v, "open/y/file", "abcde"));

    /* These fail, and the file goes on. */
    CHECK(tree_rename(v, "open/y/file", "open/none/file") == ERROR_FILE_NOT_FOUND);
    CHECK(tree_rename(v, "open/y/file", "open/..") == ERROR_FILE_BAD_NAME);
    CHECK(tree_rename(v, "open/y/file", "open/a longer name") == ERROR_FILE_IS_FOLDER);
    CHECK(tree_rename(v, "open/y", "open/y/z") == ERROR_BAD_REQUEST);
    CHECK(tree_rename(v, "open", "open/y/z") == ERROR_BAD_REQUEST);
    tree_append(writer, "f");
    CHECK(file_close(writer) == OK && tree_reads(reader, "abcdef"));
    CHECK(file_close(reader) == OK && tree_has(v, "open/y/file", "abcdef"));
    CHECK(tree_remove(v, "open/y/file") == OK && tree_remove(v, "open/y") == OK);
    CHECK(tree_remove(v, "open/a longer name") == OK);
}

static inline void tree_test_replaced_open(FileTree *v)
{
    static const FileChanges protect = { .set_read_only = true, .read_only = true };
    static const FileChanges unprotect = { .set_read_only = true };
    File *old, *new;
    uint64_t size;

    tree_put(v, "open/old", "old");
    tree_put(v, "open/new", "new");
    CHECK(tree_open(v, "open/old", OPEN_WRITE, &old) == OK);
    CHECK(tree_open(v, "open/new", OPEN_WRITE, &new) == OK);
    CHECK(tree_rename(v, "open/new", "open/old") == OK);
    tree_append(old, " 1");
    tree_append(new, " 2");
    CHECK(tree_reads(old, "old 1") && tree_reads(new, "new 2"));
    CHECK(tree_has(v, "open/old", "new 2") && tree_count(v, "open", "old", &size) == 1);
    CHECK(file_close(old) == OK && tree_has(v, "open/old", "new 2"));

    /* The marks count for who opens it later. */
    CHECK(tree_change(v, "open/old", &protect) == OK);
    tree_append(new, "!");
    CHECK(tree_try_open(v, "open/old", OPEN_WRITE) == ERROR_FILE_READ_ONLY);
    CHECK(tree_remove(v, "open/old") == ERROR_FILE_READ_ONLY);
    CHECK(tree_rename(v, "open/old", "open/kept") == OK);
    tree_append(new, "!");
    CHECK(tree_reads(new, "new 2!!"));
    CHECK(tree_try_open(v, "open/kept", OPEN_WRITE | OPEN_EMPTY) == ERROR_FILE_READ_ONLY);
    CHECK(tree_change(v, "open/kept", &unprotect) == OK && file_close(new) == OK);
    CHECK(tree_has(v, "open/kept", "new 2!!") && tree_remove(v, "open/kept") == OK);
}

/* Folders that change while they are listed. */
static inline void tree_test_listed(FileTree *v)
{
    static char name[NAME_SIZE];
    char path[40];
    bool seen[20] = { false };
    FileInfo info;
    Folder *list, *ended;

    CHECK(tree_create_folder(v, "open/listed") == OK);
    for (int i = 0; i < 20; i++) {
        snprintf(path, sizeof path, "open/listed/%d", i);
        tree_put(v, path, "x");
    }
    CHECK(tree_create_link(v, "open/listed/link", "0") == OK);
    CHECK(tree_open_folder(v, "open/listed", &list) == OK);
    for (int i = 0; i < 21; i++) {
        int n = 20;

        CHECK(folder_next(list, name, &info) == OK && name[0]);
        if (strcmp(name, "link") == 0) {
            CHECK(info.type == FILE_LINK);
        } else {
            CHECK(sscanf(name, "%d", &n) == 1 && n >= 0 && n < 20 && !seen[n] && info.size == 1);
            if (n >= 0 && n < 20)
                seen[n] = true;
        }
        if (i == 7)
            CHECK(tree_rename(v, "open/listed", "open/moved") == OK);
    }
    CHECK(folder_next(list, name, &info) == OK && !name[0]);
    folder_close(list);

    CHECK(tree_open_folder(v, "open/moved", &list) == OK);
    for (int i = 0; i < 21; i++) { /* removes each one that it gets */
        CHECK(folder_next(list, name, &info) == OK && name[0]);
        snprintf(path, sizeof path, "open/moved/%.20s", name);
        CHECK(tree_remove(v, path) == OK);
    }
    tree_put(v, "open/moved/one more", "x");
    CHECK(tree_remove(v, "open/moved/one more") == OK);
    CHECK(tree_open_folder(v, "open/moved", &ended) == OK);
    CHECK(tree_remove(v, "open/moved") == OK);
    CHECK(folder_next(list, name, &info) == OK && !name[0]);
    CHECK(folder_next(ended, name, &info) == OK && !name[0]);
    tree_put(v, "open/other", "x"); /* takes the space of the folder */
    CHECK(folder_next(ended, name, &info) == OK && !name[0]);
    CHECK(tree_remove(v, "open/other") == OK);
    folder_close(list);
    folder_close(ended);
}

static inline void tree_test_open_files(FileTree *v)
{
    CHECK(tree_create_folder(v, "open") == OK);
    tree_test_two_users(v);
    tree_test_new_contents(v);
    tree_test_removed_open(v);
    tree_test_renamed_open(v);
    tree_test_replaced_open(v);
    tree_test_listed(v);
    CHECK(tree_remove(v, "open") == OK); /* nothing was left in it */
}

#define APPENDERS 4
#define APPENDED 200 /* lines of each one */

typedef struct {
    FileTree *tree;
    int number;
    atomic_bool done;
} Appender;

static inline void tree_append_lines(void *arg)
{
    Appender *a = arg;
    char line[40];
    File *file;

    for (int i = 0; i < APPENDED; i++) {
        if (i % 50 == 0)
            CHECK(tree_open(a->tree, "appended", OPEN_WRITE | OPEN_CREATE, &file) == OK);
        snprintf(line, sizeof line, "thread %d line %3d\n", a->number, i);
        tree_append(file, line);
        if (i % 50 == 49)
            CHECK(file_close(file) == OK);
    }
    atomic_store(&a->done, true);
}

/* Several threads write at the end of one file: no line is lost or mixed. */
static inline void tree_test_appends(FileTree *v)
{
    static Appender appenders[APPENDERS];
    int next[APPENDERS] = { 0 }, number, line;
    char text[20] = "";
    size_t got;
    File *file;

    for (int i = 0; i < APPENDERS; i++) {
        appenders[i].tree = v;
        appenders[i].number = i;
        atomic_store(&appenders[i].done, false);
        CHECK(thread_create("appender", tree_append_lines, &appenders[i], 16384,
                            PRIORITY_NORMAL) != NULL);
    }
    for (int i = 0; i < APPENDERS; i++)
        while (!atomic_load(&appenders[i].done))
            thread_sleep(1);
    CHECK(tree_open(v, "appended", OPEN_READ, &file) == OK);
    for (int i = 0; i < APPENDERS * APPENDED; i++) {
        bool right = file_read(file, (uint64_t)i * 18, text, 18, &got) == OK && got == 18 &&
                     sscanf(text, "thread %d line %d\n", &number, &line) == 2 && number >= 0 &&
                     number < APPENDERS && line == next[number]++;

        CHECK(right);
        if (!right)
            break;
    }
    CHECK(file_read(file, APPENDERS * APPENDED * 18, text, 1, &got) == OK && got == 0);
    CHECK(file_close(file) == OK && tree_remove(v, "appended") == OK);
}

#endif

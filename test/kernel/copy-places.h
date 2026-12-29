/* For the tests of copy: files, folders and marks in /tmp and on cards in memory, and a copy in a thread. */
#ifndef TEST_COPY_PLACES_H
#define TEST_COPY_PLACES_H

#include "block.h"
#include "copy.h"
#include "database.h"
#include "memory-cards.h"
#include "resolver.h"

#define STACK 16384
#define MB (1024 * 1024)
#define DATE "2026-12-28T12:34:56.000000Z"

/* ---- Files ---- */

static inline uint8_t byte_at(size_t position, int seed)
{
    return (uint8_t)(position * 7 + position / 251 + (size_t)seed);
}

static inline void make_file(const char *path, size_t size, int seed)
{
    uint8_t *data = mem_alloc(size + 1);
    Block *file;

    CHECK(data != NULL);
    for (size_t i = 0; i < size; i++)
        data[i] = byte_at(i, seed);
    CHECK(block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &file) == OK);
    CHECK(block_write(file, 0, data, size, NULL) == OK && block_close(file) == OK);
    mem_free(data);
}

/* Has it this size and these bytes? */
static inline bool block_is(Block *file, size_t size, int seed)
{
    uint8_t *data = mem_alloc(size + 1);
    size_t got;
    bool same = data && block_read(file, 0, data, size + 1, &got) == OK && got == size;

    for (size_t i = 0; i < size && same; i++)
        same = data[i] == byte_at(i, seed);
    mem_free(data);
    return same;
}

static inline bool file_is(const char *path, size_t size, int seed)
{
    Block *file;

    if (block_open(path, OPEN_READ, &file) != OK)
        return false;
    bool same = block_is(file, size, seed);
    return block_close(file) == OK && same;
}

/* ---- Folders ---- */

static inline Database *open_folder(const char *path)
{
    Database *db;

    CHECK(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    return db;
}

/* By the folder, so that a link counts too. */
static inline bool is_there(const char *folder, const char *key)
{
    Database *db = open_folder(folder);
    DbType type;
    bool there = db_get_type(db, key, &type) == OK;

    CHECK(db_close(db) == OK);
    return there;
}

static inline void remove_name(const char *folder, const char *key)
{
    Database *db = open_folder(folder);
    char mark[300];

    snprintf(mark, sizeof mark, "%s/read_only", key);
    CHECK(db_set_bool(db, mark, false) == OK && db_remove(db, key) == OK && db_close(db) == OK);
}

static inline void make(const char *folder, const char *key, const char *type, const char *target)
{
    Database *db = open_folder(folder);
    char inside[300];

    CHECK(db_set_empty(db, key, DB_OBJECT) == OK);
    snprintf(inside, sizeof inside, "%s/type", key);
    CHECK(db_set_text(db, inside, type) == OK);
    snprintf(inside, sizeof inside, "%s/to", key);
    if (target)
        CHECK(db_set_text(db, inside, target) == OK);
    CHECK(db_close(db) == OK);
}

static inline void mark(const char *folder, const char *key, bool executable, bool read_only)
{
    Database *db = open_folder(folder);
    char inside[300];

    snprintf(inside, sizeof inside, "%s/date", key);
    CHECK(db_set_text(db, inside, DATE) == OK);
    if (executable) {
        snprintf(inside, sizeof inside, "%s/executable", key);
        CHECK(db_set_bool(db, inside, true) == OK);
    }
    snprintf(inside, sizeof inside, "%s/read_only", key);
    CHECK(db_set_bool(db, inside, read_only) == OK && db_close(db) == OK);
}

static inline bool has_marks(const char *folder, const char *key, bool executable, bool read_only,
                      bool same_date)
{
    Database *db = open_folder(folder);
    char inside[300], date[40];
    bool found_executable = false, found_read_only;

    snprintf(inside, sizeof inside, "%s/date", key);
    CHECK(db_get_text(db, inside, date, sizeof date, NULL) == OK);
    snprintf(inside, sizeof inside, "%s/executable", key);
    Error e = db_get_bool(db, inside, &found_executable);
    CHECK(e == OK || e == ERROR_NOT_FOUND); /* a link has none */
    snprintf(inside, sizeof inside, "%s/read_only", key);
    CHECK(db_get_bool(db, inside, &found_read_only) == OK && db_close(db) == OK);
    return found_executable == executable && found_read_only == read_only &&
           (strcmp(date, DATE) == 0) == same_date;
}

static inline bool leads_to(const char *folder, const char *key, const char *expected)
{
    Database *db = open_folder(folder);
    char inside[300], target[100];

    snprintf(inside, sizeof inside, "%s/to", key);
    Error e = db_get_text(db, inside, target, sizeof target, NULL);
    CHECK(db_close(db) == OK);
    return e == OK && strcmp(target, expected) == 0;
}

/* No part of a copy is left. */
static inline bool is_clean(const char *folder)
{
    static char name[NAME_SIZE];
    Database *db = open_folder(folder);
    DbValue value = { 0 };
    Keys *keys;
    bool clean = true;

    CHECK(db_keys_start(db, "", &keys) == OK);
    while (db_keys_next(keys, name, sizeof name, &value) == OK)
        clean &= !strstr(name, ".copying");
    db_keys_end(keys);
    CHECK(db_close(db) == OK);
    return clean;
}

static inline bool all_clean(void)
{
    return is_clean("/tmp") && is_clean("/sd") && is_clean("/sd2");
}

static inline void wait_for(const char *path)
{
    OpenResource *open = NULL;

    WAIT_SOON(resolver_open(path, OPEN_READ, &open) == OK);
    CHECK(open != NULL);
    resolver_close(open);
}

/* ---- In a thread of its own ---- */

typedef struct {
    const char *from, *to;
    bool replace, moves;
    CopyProgress progress;
    atomic_int result; /* -1: not yet */
} Work;

static inline void do_work(void *arg)
{
    Work *w = arg;

    atomic_store(&w->result, w->moves ? files_move(w->from, w->to, w->replace, &w->progress)
                                      : files_copy(w->from, w->to, w->replace, &w->progress));
}

static inline void start_work(Work *w)
{
    w->progress = (CopyProgress)COPY_PROGRESS_START;
    atomic_store(&w->result, -1);
    CHECK(thread_create("copier", do_work, w, STACK, PRIORITY_NORMAL) != NULL);
}

static inline Error end_of(Work *w)
{
    WAIT_SOON(atomic_load(&w->result) != -1);
    return (Error)atomic_load(&w->result);
}

#endif

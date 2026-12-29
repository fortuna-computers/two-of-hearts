/* Many files on one card, each with an id of its own: also for the PC's tests, with other kinds of card. */
#ifndef MANY_IDS_H
#define MANY_IDS_H

#include <stdlib.h>

#include "database.h"
#include "test.h"

static inline int compare_ids(const void *a, const void *b)
{
    int64_t one = *(const int64_t *)a, two = *(const int64_t *)b;

    return one < two ? -1 : one > two;
}

#define IDS_IN_FOLDER 100 /* a large folder is slow */

/* A new folder in `where`, with files 0, 1..., all empty. Their ids go to `ids`. */
static inline void make_id_folder(const char *where, const char *name, int count, int64_t *ids,
                                  int64_t *device)
{
    char path[64], key[32];
    Stream *stream;
    Database *db;

    CHECK(db_open(where, OPEN_WRITE, &db, NULL, 0) == OK && db_set_empty(db, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_text(db, key, "folder") == OK && db_close(db) == OK);
    for (int i = 0; i < count; i++) {
        snprintf(path, sizeof path, "%s/%s/%d", where, name, i);
        CHECK(stream_open(path, OPEN_WRITE | OPEN_NEW, &stream, 0) == OK && stream_close(stream) == OK);
    }
    snprintf(path, sizeof path, "%s/%s", where, name);
    CHECK(db_open(path, OPEN_READ, &db, NULL, 0) == OK);
    for (int i = 0; i < count; i++) {
        int64_t on = 0;

        snprintf(key, sizeof key, "%d/id", i);
        CHECK(db_get_int(db, key, &ids[i]) == OK && ids[i] != 0);
        snprintf(key, sizeof key, "%d/device", i);
        CHECK(db_get_int(db, key, &on) == OK && on != 0 && (*device == 0 || on == *device));
        *device = on;
    }
    CHECK(db_close(db) == OK);
}

static inline void remove_id_folder(const char *where, const char *name, int count)
{
    char path[64], key[32];
    Database *db;

    snprintf(path, sizeof path, "%s/%s", where, name);
    CHECK(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK);
    for (int i = 0; i < count; i++) {
        snprintf(key, sizeof key, "%d", i);
        CHECK(db_remove(db, key) == OK);
    }
    CHECK(db_close(db) == OK && db_open(where, OPEN_WRITE, &db, NULL, 0) == OK);
    CHECK(db_remove(db, name) == OK && db_close(db) == OK);
}

/* In folders of `where`, such as "/sd", which go away again. count: hundreds. */
static inline void test_many_ids(const char *where, int count)
{
    int64_t *ids = mem_alloc((size_t)count * sizeof *ids), device = 0;
    char name[16];

    CHECK(ids && count % IDS_IN_FOLDER == 0);
    for (int i = 0; i < count; i += IDS_IN_FOLDER) {
        snprintf(name, sizeof name, "ids %d", i);
        make_id_folder(where, name, IDS_IN_FOLDER, ids + i, &device);
    }
    qsort(ids, (size_t)count, sizeof *ids, compare_ids);
    for (int i = 1; i < count; i++)
        CHECK(ids[i] != ids[i - 1]);
    for (int i = 0; i < count; i += IDS_IN_FOLDER) {
        snprintf(name, sizeof name, "ids %d", i);
        remove_id_folder(where, name, IDS_IN_FOLDER);
    }
    mem_free(ids);
}

#endif

/* For the tests of settings: a card in memory, with files, and the log. */
#ifndef SETTINGS_TESTS_H
#define SETTINGS_TESTS_H

#include "database-values.h"

#include "card-files.h"
#include "log.h"
#include "memory-cards.h"
#include "rom.h"
#include "settings.h"
#include "stream.h"

static inline Error try_put(const char *path, const char *text)
{
    Stream *stream;
    Error e = stream_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &stream, 0);

    if (e != OK)
        return e;
    e = stream_write(stream, text, strlen(text), NULL, 0);
    Error closed = stream_close(stream);
    return e == OK ? closed : e;
}

static inline void put_file(const char *path, const char *text)
{
    CHECK(try_put(path, text) == OK);
}

/* Is this all of the text at the path, of a file or database? NULL: nothing is there. */
static inline bool file_is(const char *path, const char *text)
{
    static char got[1024];
    Stream *stream;
    size_t size = 0;
    Error e = stream_open(path, OPEN_READ, &stream, 0);

    if (e != OK)
        return !text && e == ERROR_FILE_NOT_FOUND;
    e = stream_read(stream, got, sizeof got - 1, &size, 0);
    CHECK(e == OK || e == ERROR_STREAM_END);
    CHECK(stream_close(stream) == OK);
    got[size] = '\0';
    bool same = text && strcmp(got, text) == 0;
    if (!same) {
        test_print("found: ");
        test_print(got);
        test_print("\n");
    }
    return same;
}

/* to NULL: a folder; or else a link. */
static inline void create(const char *folder, const char *name, const char *to)
{
    Database *db = open_db(folder, OPEN_WRITE);
    char key[32];

    CHECK(db_set_empty(db, name, DB_OBJECT) == OK);
    snprintf(key, sizeof key, "%s/type", name);
    CHECK(db_set_text(db, key, to ? "link" : "folder") == OK);
    snprintf(key, sizeof key, "%s/to", name);
    CHECK(!to || db_set_text(db, key, to) == OK);
    CHECK(db_close(db) == OK);
}

static inline Error remove_in(const char *folder, const char *name)
{
    Database *db = open_db(folder, OPEN_WRITE);
    Error e = db_remove(db, name);

    if (e == OK)
        e = db_flush(db);
    db_abandon(db);
    return e;
}

static inline Error set_and_flush(Database *db, const char *key, int64_t value)
{
    Error e = db_set_int(db, key, value);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db);
    return e;
}

/* How many times the log has this. */
static inline unsigned logged(const char *text)
{
    char *all = mem_alloc(65537);
    unsigned count = 0;

    all[log_read(all, 65536)] = '\0';
    for (const char *at = all; (at = strstr(at, text)); at++)
        count++;
    mem_free(all);
    return count;
}

/* The most that a thread needed, for the size of its stack in platform_limits.h. */
static inline void log_stack(const char *thread)
{
    static ThreadInfo list[64];
    size_t count = threads_list(list, 64);

    for (size_t i = 0; i < count && i < 64; i++)
        if (strcmp(list[i].name, thread) == 0)
            log_info("test", "the thread %s used %u bytes of its stack", thread, (unsigned)list[i].stack_used);
}

static inline void card_in(void)
{
    put_in(&cards[0]);
    WAIT_SOON(card_next(NULL) != NULL);
    CHECK(type_is(open_db("/", OPEN_READ), "sd", DB_OBJECT)); /* never closed: it holds nothing */
}

static inline bool card_is_gone(void)
{
    Database *db = NULL;
    Error e = db_open("/sd", OPEN_READ, &db, NULL, 0);

    if (db)
        db_abandon(db);
    return e == ERROR_FILE_NOT_FOUND;
}

static inline void card_out(void)
{
    take_out(&cards[0]);
    WAIT_SOON(card_is_gone());
}

#endif

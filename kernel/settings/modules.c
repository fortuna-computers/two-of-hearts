/* What the kernel's modules use of /settings/system: reading, and saving a little later. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "database.h"
#include "kernel.h"
#include "log.h"
#include "platform.h"
#include "platform_limits.h"
#include "settings.h"

#define SYSTEM_PATH "/settings/system"
#define STILL_US 2000000u /* a value is saved after so long without changes */

typedef struct Registered Registered;
struct Registered {
    void (*ready)(void);
    Registered *next;
};

/* A value to be saved. A new value is a new Entry. */
typedef struct Entry Entry;
struct Entry {
    Entry *next;
    uint64_t due_us;
    DbValue value; /* a bool, a whole number, or a text, which is in `memory` */
    const char *key;
    bool changed; /* only for the save: it is in the changes to be flushed */
    char memory[];
};

static Registered *registered;
static atomic_bool started;
static Database *settings; /* always open, so that the file isn't read for each value. Only read */
static Thread *saver;

static Lock saving;    /* held during a save, so that settings_stop waits for it. Before list_lock */
static Lock list_lock; /* covers what follows. Modules call with their locks held, so nothing is waited for under it */
static bool stopped;
static Entry *waiting;
static Entry *leaving; /* being saved. Changed only with both locks, so with `saving` it can be read */

static void check_started(const char *function, const char *key)
{
    if (!atomic_load(&started))
        kernel_crash("%s(\"%s\") before settings_start", function, key);
}

/* ---- The lists. With list_lock ---- */

/* Where the link to it is, or the last one, which is NULL. */
static Entry **find_link(Entry **list, const char *key)
{
    while (*list && strcmp((*list)->key, key) != 0)
        list = &(*list)->next;
    return list;
}

static Entry *take_out(Entry **link)
{
    Entry *entry = *link;

    if (entry)
        *link = entry->next;
    return entry;
}

static void put_first(Entry **list, Entry *entry)
{
    entry->next = *list;
    *list = entry;
}

/* ---- Reading ---- */

/* What a module saved, and isn't in the file yet. False: nothing. value has the memory for a text, as in `get`. */
static bool find_unsaved(const char *key, DbType type, DbValue *value, Error *e)
{
    lock(&list_lock);
    const Entry *entry = *find_link(&waiting, key);
    if (!entry)
        entry = *find_link(&leaving, key);
    if (entry && entry->value.type != type)
        *e = ERROR_WRONG_TYPE;
    else if (entry && type == DB_TEXT)
        *e = db_value_set_text(value, entry->value.text);
    else if (entry)
        *e = OK;
    if (entry && *e == OK && type != DB_TEXT)
        *value = entry->value;
    unlock(&list_lock);
    return entry;
}

static bool was_read(const char *key, Error e)
{
    if (e != OK && e != ERROR_NOT_FOUND)
        log_error("settings", "%s ignored: %s", key,
                  e == ERROR_BAD_REQUEST ? "its text is too long" : error_text(e));
    return e == OK;
}

int64_t settings_int(const char *key, int64_t otherwise)
{
    DbValue value;
    Error e;

    check_started(__func__, key);
    if (!find_unsaved(key, DB_INT, &value, &e))
        e = db_get_int(settings, key, &value.integer);
    return was_read(key, e) ? value.integer : otherwise;
}

bool settings_bool(const char *key, bool otherwise)
{
    DbValue value;
    Error e;

    check_started(__func__, key);
    if (!find_unsaved(key, DB_BOOL, &value, &e))
        e = db_get_bool(settings, key, &value.boolean);
    return was_read(key, e) ? value.boolean : otherwise;
}

void settings_text(const char *key, char *to, size_t size, const char *otherwise)
{
    Error e;

    check_started(__func__, key);
    if (!find_unsaved(key, DB_TEXT, &(DbValue){ .text = to, .text_size = size }, &e))
        e = db_get_text(settings, key, to, size, NULL);
    if (!was_read(key, e))
        snprintf(to, size, "%s", otherwise);
}

/* ---- Changing ---- */

static void log_not_saved(const char *key, Error e)
{
    log_error("settings", "%s not saved: %s", key, error_text(e));
}

static Entry *create_entry(const char *key, const DbValue *value)
{
    size_t key_size = strlen(key) + 1, text_size = value->type == DB_TEXT ? strlen(value->text) + 1 : 0;
    Entry *entry = mem_alloc(sizeof *entry + key_size + text_size);

    if (!entry)
        return NULL;
    *entry = (Entry){ .due_us = time_now_us() + STILL_US, .value = *value, .key = entry->memory };
    memcpy(entry->memory, key, key_size);
    if (text_size > 0) {
        entry->value.text = entry->memory + key_size;
        memcpy(entry->value.text, value->text, text_size);
    }
    return entry;
}

static void save_later(const char *function, const char *key, DbValue value)
{
    check_started(function, key);
    Entry *entry = create_entry(key, &value), *unused = entry;
    if (!entry) {
        log_not_saved(key, ERROR_NO_MEMORY);
        return;
    }
    lock(&list_lock);
    if (!stopped) {
        unused = take_out(find_link(&waiting, key));
        put_first(&waiting, entry);
    }
    unlock(&list_lock);
    mem_free(unused);
    thread_wake(saver);
}

void settings_save_int(const char *key, int64_t value)
{
    save_later(__func__, key, (DbValue){ .type = DB_INT, .integer = value });
}

void settings_save_bool(const char *key, bool value)
{
    save_later(__func__, key, (DbValue){ .type = DB_BOOL, .boolean = value });
}

void settings_save_text(const char *key, const char *value)
{
    save_later(__func__, key, (DbValue){ .type = DB_TEXT, .text = (char *)value });
}

/* ---- Saving. With `saving` ---- */

/* Without memory: no, since saving it again does no harm. */
static bool has_text(Database *db, const char *key, const char *text)
{
    size_t size = strlen(text) + 1;
    char *present = mem_alloc(size);
    bool same = present && db_get_text(db, key, present, size, NULL) == OK && strcmp(present, text) == 0;

    mem_free(present);
    return same;
}

static bool has_value(Database *db, const Entry *entry)
{
    int64_t integer;
    bool boolean;

    switch (entry->value.type) {
    case DB_INT:
        return db_get_int(db, entry->key, &integer) == OK && integer == entry->value.integer;
    case DB_BOOL:
        return db_get_bool(db, entry->key, &boolean) == OK && boolean == entry->value.boolean;
    default:
        return has_text(db, entry->key, entry->value.text);
    }
}

/* The objects that the key is in, such as "audio" of "audio/volume". */
static Error create_parents(Database *db, const char *key)
{
    Error e = OK;
    char *parent = mem_alloc(strlen(key) + 1);

    if (!parent)
        return ERROR_NO_MEMORY;
    strcpy(parent, key);
    for (char *end = strchr(parent, '/'); end && e == OK; end = strchr(end + 1, '/')) {
        DbType type;

        *end = '\0';
        e = db_get_type(db, parent, &type);
        if (e == ERROR_NOT_FOUND)
            e = db_set_empty(db, parent, DB_OBJECT);
        *end = '/';
    }
    mem_free(parent);
    return e;
}

static Error set_value(Database *db, const Entry *entry)
{
    Error e = create_parents(db, entry->key);

    return e == OK ? db_change(db, &(DbChange){ .action = DB_SET, .key = entry->key, .value = entry->value }) : e;
}

/* One that can't be set doesn't stop the others. False: there is nothing to flush. */
static bool set_leaving(Database *db)
{
    bool any = false;

    for (Entry *entry = leaving; entry; entry = entry->next) {
        if (has_value(db, entry))
            continue;
        Error e = set_value(db, entry);
        entry->changed = e == OK;
        any |= entry->changed;
        if (e != OK)
            log_not_saved(entry->key, e);
    }
    return any;
}

/* Opened again for each save, so that the present values are those of the card that is in now. */
static void write_leaving(void)
{
    Database *db;
    Error e = db_open(SYSTEM_PATH, OPEN_WRITE, &db, NULL, 0);

    if (e != OK) {
        for (const Entry *entry = leaving; entry; entry = entry->next)
            log_not_saved(entry->key, e);
        return;
    }
    if (set_leaving(db)) {
        e = db_flush(db);
        for (const Entry *entry = leaving; e != OK && entry; entry = entry->next)
            if (entry->changed)
                log_not_saved(entry->key, e);
    }
    db_abandon(db);
}

static void choose_leaving(bool all)
{
    uint64_t now = time_now_us();

    lock(&list_lock);
    for (Entry **link = &waiting; *link;) {
        if (all || (*link)->due_us <= now)
            put_first(&leaving, take_out(link));
        else
            link = &(*link)->next;
    }
    unlock(&list_lock);
}

static void free_leaving(void)
{
    Entry *entry;

    do {
        lock(&list_lock);
        entry = take_out(&leaving);
        unlock(&list_lock);
        mem_free(entry);
    } while (entry);
}

static void save_waiting(bool all)
{
    lock(&saving);
    choose_leaving(all);
    if (leaving)
        write_leaving();
    free_leaving();
    unlock(&saving);
}

/* ---- The thread ---- */

static uint32_t ms_to_next(void)
{
    uint64_t next = UINT64_MAX, now = time_now_us();

    lock(&list_lock);
    for (const Entry *entry = waiting; entry; entry = entry->next)
        if (entry->due_us < next)
            next = entry->due_us;
    unlock(&list_lock);
    if (next == UINT64_MAX)
        return FOREVER;
    return next > now ? (uint32_t)((next - now + 999) / 1000) : 0;
}

static void run_saver(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t ms = ms_to_next();

        if (ms > 0)
            thread_sleep(ms);
        else
            save_waiting(false);
    }
}

/* ---- The start and the end ---- */

void settings_register(void (*ready)(void))
{
    if (atomic_load(&started))
        kernel_crash("settings_register after settings_start");
    Registered *r = mem_alloc(sizeof *r);
    if (!r)
        kernel_crash("no memory for settings_register");
    *r = (Registered){ .ready = ready, .next = registered };
    registered = r;
}

void settings_start(void)
{
    lock_init(&saving);
    lock_init(&list_lock);
    Error e = db_open(SYSTEM_PATH, OPEN_READ, &settings, NULL, 0);
    if (e != OK)
        kernel_crash("cannot open " SYSTEM_PATH ": %s", error_text(e));
    saver = thread_create("settings", run_saver, NULL, SETTINGS_STACK_SIZE, PRIORITY_NORMAL);
    if (!saver)
        kernel_crash("no memory for the thread settings");
    atomic_store(&started, true);
    for (const Registered *r = registered; r; r = r->next)
        r->ready();
}

void settings_stop(void)
{
    if (!atomic_load(&started))
        return;
    lock(&list_lock);
    stopped = true;
    unlock(&list_lock);
    save_waiting(true);
}

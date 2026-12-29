/* Each subscription is a resource of its own, a stream that no path has. It is beside the database in its
 * Place, so the resolver ends both when the device goes away. */
#include "resolver/subscriptions.h"

#include <string.h>

#include "kernel.h"
#include "platform.h"
#include "resolver/db-file.h"
#include "resolver/db-key.h"
#include "resolver/db-open.h"
#include "resolver/places.h"

typedef struct Subscription Subscription;
struct Subscription {
    Resource resource;        /* first */
    const Resource *database; /* only compared */
    bool changed;             /* there is a message */
    Subscription *next;
    char key[];
};

static Lock subscriptions_lock; /* covers the list and each `changed`. Under it only that of waits.c is taken */
static Subscription *first;

void subscriptions_init(void)
{
    lock_init(&subscriptions_lock);
}

/* ---- The stream ---- */

static Error read_change(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                         char *sender)
{
    Subscription *s = (Subscription *)resource;

    (void)position;
    (void)size;
    (void)sender;
    *got = 0;
    lock(&subscriptions_lock);
    bool changed = s->changed;
    if (to)
        s->changed = false;
    unlock(&subscriptions_lock);
    return changed ? OK : ERROR_NOTHING_NOW;
}

static void close_subscription(Resource *resource)
{
    Subscription **link = &first, *s = (Subscription *)resource;

    lock(&subscriptions_lock);
    while (*link != s)
        link = &(*link)->next;
    *link = s->next;
    unlock(&subscriptions_lock);
    mem_free(s);
}

static Subscription *create(const Resource *database, const char *key)
{
    size_t size = strlen(key) + 1;
    Subscription *s = mem_alloc(sizeof *s + size);

    if (!s)
        return NULL;
    *s = (Subscription){
        .resource = { .type = RESOURCE_STREAM, .read = read_change, .close = close_subscription },
        .database = database,
    };
    memcpy(s->key, key, size);
    lock(&subscriptions_lock);
    s->next = first;
    first = s;
    unlock(&subscriptions_lock);
    return s;
}

Error db_subscribe(Database *db, const char *key, Stream **changes)
{
    Resource *database;
    OpenResource *open;

    *changes = NULL;
    if (!db_key_is_valid(key))
        return ERROR_BAD_REQUEST;
    Error e = file_database_begin(db->open, &database);
    if (e != OK)
        return e;
    resolver_end(db->open);
    Subscription *s = create(database, key);
    if (!s)
        return ERROR_NO_MEMORY;
    e = places_open_beside(db->open, &s->resource, &open);
    if (e != OK) {
        close_subscription(&s->resource);
        return e;
    }
    /* From here on it may be freed at any time, by resolver_remove. */
    e = stream_create(open, &s->resource, db, changes);
    if (e != OK)
        resolver_close(open);
    return e;
}

/* ---- Telling ---- */

/* Is one of the two keys the other, or above it? Each name can be written in only one way, so the text is
 * enough. */
static bool touches(const char *key, const char *changed, size_t length)
{
    size_t own = strlen(key), shorter = own < length ? own : length;

    if (memcmp(key, changed, shorter) != 0)
        return false;
    return shorter == 0 || own == length || (own > length ? key : changed)[shorter] == '/';
}

/* The key is the first `length` bytes. */
static void tell(const Resource *resource, const char *key, size_t length)
{
    lock(&subscriptions_lock);
    for (Subscription *s = first; s; s = s->next)
        if (s->database == resource && touches(s->key, key, length)) {
            s->changed = true;
            resolver_ready(&s->resource);
        }
    unlock(&subscriptions_lock);
}

/* Is there a list at the first `length` bytes of the key? Asked after the update: if it was one and isn't
 * any more, the change that did that tells all who are inside it. Without memory: yes, since telling too
 * many does no harm. */
static bool is_list(Resource *resource, const char *key, size_t length)
{
    DbValue value = { 0 };

    if (resource->type != RESOURCE_DATABASE || !resource->get)
        return false;
    char *list = mem_alloc(length + 1);
    if (!list)
        return true;
    memcpy(list, key, length);
    list[length] = '\0';
    Error e = resource->get(resource, list, &value);
    mem_free(list);
    return e == OK ? value.type == DB_LIST : e == ERROR_NO_MEMORY;
}

/* Something came to this key or left it: in a list, that changes the positions after it. */
static void tell_place(Resource *resource, const char *key)
{
    const char *slash = strrchr(key, '/');
    size_t parent = slash ? (size_t)(slash - key) : 0;

    tell(resource, key, is_list(resource, key, parent) ? parent : strlen(key));
}

static bool is_new_item(const char *key)
{
    const char *slash = strrchr(key, '/');

    return strcmp(slash ? slash + 1 : key, "-") == 0;
}

void subscriptions_tell(Resource *resource, const DbChange *changes)
{
    for (const DbChange *c = changes; c->action; c++) {
        if (c->action == DB_REMOVE || c->action == DB_MOVE || (c->action == DB_SET && is_new_item(c->key)))
            tell_place(resource, c->key);
        else
            tell(resource, c->key, strlen(c->key));
        if (c->action == DB_MOVE)
            tell_place(c->to ? c->to : resource, c->new_key);
    }
}

void resolver_changed(Resource *resource, const char *key)
{
    if (!db_key_is_valid(key))
        kernel_crash("resolver_changed: \"%s\" isn't a key", key ? key : "NULL");
    tell(resource, key, strlen(key));
}

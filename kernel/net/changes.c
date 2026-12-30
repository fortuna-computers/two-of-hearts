#include "net/changes.h"

#include <string.h>

#include "net/begin.h"
#include "net/entry.h"
#include "resolver/folder.h"

/* One thing that is asked for. Large: not for the stack. */
typedef struct {
    Protocol protocol;
    bool removes;
    char name[NAME_SIZE];
    const char *to; /* or NULL: a server */
    uint16_t port;
    char other[NAME_SIZE]; /* the name of the change that is being read */
} Request;

/* One of the values of what is created. */
static Error read_value(Request *r, const char *field, const DbValue *value, bool *has_port)
{
    Destination to;

    if (strcmp(field, "to") == 0) {
        r->to = value->text;
        return value->type == DB_TEXT && destination_from_text(value->text, &to) ? OK : ERROR_BAD_REQUEST;
    }
    *has_port = true;
    r->port = (uint16_t)value->integer;
    return strcmp(field, "port") == 0 && value->type == DB_INT && value->integer >= 0 &&
                   value->integer <= UINT16_MAX ? OK : ERROR_BAD_REQUEST;
}

/* All that is set of what is created, one after the other. */
static Error read_values(const DbChange **changes, Request *r)
{
    bool has_port = false;
    const char *field;
    Error e = OK;

    for (; e == OK && (*changes)->action == DB_SET; (*changes)++) {
        e = folder_split((*changes)->key, r->other, &field);
        if (e == OK && (!*field || strcmp(r->other, r->name) != 0))
            break; /* of the next one */
        e = e == OK ? read_value(r, field, &(*changes)->value, &has_port) : ERROR_BAD_REQUEST;
    }
    return e == OK && has_port == (r->to != NULL) ? ERROR_BAD_REQUEST : e; /* both, or neither */
}

/* Reads the next one, and moves *changes after it. */
static Error read_request(const DbChange **changes, Request *r)
{
    const DbChange *now = *changes;
    const char *field;

    r->removes = now->action == DB_REMOVE;
    r->to = NULL;
    if (now->action != DB_SET && now->action != DB_REMOVE)
        return ERROR_NOT_SUPPORTED;
    Error e = folder_split(now->key, r->name, &field);
    if (e == ERROR_NOT_FOUND || (e == OK && *field))
        return ERROR_NOT_SUPPORTED; /* a value of what is there already */
    if (e != OK)
        return e;
    (*changes)++;
    if (r->removes)
        return OK;
    if (!entry_is_name(r->name))
        return ERROR_FILE_BAD_NAME;
    return now->value.type == DB_OBJECT ? read_values(changes, r) : ERROR_BAD_REQUEST;
}

/* Will it be there, once the changes before `now` are made? A name is written in only one way in a key. */
static bool will_exist(const Request *r, const DbChange *first, const DbChange *now)
{
    for (const DbChange *c = now; c-- > first;)
        if (strcmp(c->key, now->key) == 0)
            return c->action == DB_SET;
    return entry_exists(r->protocol, r->name);
}

static Error check_all(const DbChange *changes, Request *r)
{
    lock(&net_lock);
    unsigned count = entries_count;
    unlock(&net_lock);
    for (const DbChange *next = changes; next->action;) {
        const DbChange *now = next;
        Error e = read_request(&next, r);

        if (e != OK)
            return e;
        bool exists = will_exist(r, changes, now);
        if (exists != r->removes)
            return exists ? ERROR_FILE_EXISTS : ERROR_FILE_NOT_FOUND;
        if (!r->removes && count >= NET_ENTRIES)
            return ERROR_NO_MEMORY;
        count += r->removes ? -1u : 1u;
    }
    return OK;
}

static Error make(const Request *r)
{
    if (r->removes)
        return entry_remove(r->protocol, r->name);
    return r->to ? begin_created_connection(r->protocol, r->name, r->to)
                 : begin_server(r->protocol, r->name, r->port, NULL);
}

/* Those created from `first` until `end`. */
static void take_back(const DbChange *first, const DbChange *end, Request *r)
{
    while (first < end && read_request(&first, r) == OK)
        if (!r->removes)
            entry_remove(r->protocol, r->name);
}

Error changes_make(Protocol protocol, const DbChange *changes)
{
    Request *r = mem_alloc(sizeof *r);

    if (!r)
        return ERROR_NO_MEMORY;
    r->protocol = protocol;
    Error e = check_all(changes, r);
    for (const DbChange *next = changes; e == OK && next->action;) {
        const DbChange *now = next;

        e = read_request(&next, r);
        if (e == OK)
            e = make(r);
        if (e != OK)
            take_back(changes, now, r);
    }
    mem_free(r);
    return e;
}

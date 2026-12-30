#include "net/entry.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "process.h"
#include "resolver.h"
#include "resolver/folder.h"
#include "resolver/named.h"

#define NUMBER_SIZE 12 /* a name that is a number */
#define LIMIT_US 30000000u

static Entry *entries; /* covered by net_lock, as the next ones */
unsigned entries_count;
static uint64_t last_id;

/* ---- States. With net_lock ---- */

void entry_wake(Entry *e)
{
    resolver_ready(&e->data.resource);
    if (e->wake)
        e->wake(e);
}

void entry_changed(Entry *e)
{
    entry_wake(e);
    resolver_changed(&e->settings.resource, "");
}

void entry_fail(Entry *e, Error error)
{
    if (e->state == SERVING)
        net_servers_changed(e->protocol, e->port);
    e->state = FAILED;
    e->error = error;
    entry_changed(e);
}

void entry_give_work(Entry *e)
{
    e->work = true;
    net_wake();
}

Entry *entry_find_owner(const void *owner)
{
    Entry *e = entries;

    while (e && (!e->owner || e->owner != owner))
        e = e->next;
    return e;
}

Entry *entry_find_server(Protocol protocol, uint16_t port)
{
    Entry *e = entries;

    while (e && (e->state != SERVING || e->protocol != protocol || e->port != port))
        e = e->next;
    return e;
}

Entry *entry_next_visitor(const Entry *after, const Entry *server)
{
    Entry *e = after ? after->next : entries;

    while (e && (e->server != server || e->id == 0))
        e = e->next;
    return e;
}

Error entry_check(const Entry *e)
{
    switch (e->state) {
    case OPEN:
    case SERVING: return OK;
    case FAILED: return e->error;
    case ENDED: return ERROR_GONE;
    default: return ERROR_NOTHING_NOW;
    }
}

/* ---- The driver's side ---- */

NetworkConnection *entry_begin_call(Entry *e, Device **d)
{
    return e->driver && net_begin_locked(d) == OK ? e->driver : NULL;
}

Error entry_begin_data(Entry *e, NetworkConnection **driver, Device **d)
{
    lock(&net_lock);
    Error error = entry_check(e);
    if (error == OK) {
        *driver = entry_begin_call(e, d);
        if (!*driver) { /* it is stopping, and will soon tell so */
            error = ERROR_NETWORK_CONNECTION_LOST;
            entry_fail(e, error);
        }
    }
    unlock(&net_lock);
    return error;
}

void entry_has_data(const void *owner)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e)
        resolver_ready(&e->data.resource);
    unlock(&net_lock);
}

void entry_has_room(const void *owner)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e) {
        e->room = e->room_came = true;
        entry_wake(e);
    }
    unlock(&net_lock);
}

void entry_close_driver(Entry *e)
{
    Device *d;

    lock(&net_lock);
    NetworkConnection *driver = entry_begin_call(e, &d);
    e->driver = NULL;
    e->owner = NULL;
    unlock(&net_lock);
    if (driver) {
        network_close(d, driver);
        net_end(d);
    }
}

void entries_lost(void)
{
    for (Entry *e = entries; e; e = e->next) {
        e->driver = NULL;
        e->owner = NULL;
        if (e->state != FAILED && e->state != ENDED)
            entry_fail(e, ERROR_NETWORK_CONNECTION_LOST);
    }
}

/* ---- `settings` ---- */

static Error give_text(DbValue *value, const char *text)
{
    return text && *text ? db_value_set_text(value, text) : ERROR_NOT_FOUND;
}

static Error give_int(DbValue *value, int integer)
{
    value->type = DB_INT;
    value->integer = integer;
    return OK;
}

Error entry_get(const Entry *e, const char *key, DbValue *value)
{
    static const char states[][11] = {
        [FINDING] = "connecting", [CONNECTING] = "connecting", [OPEN] = "open", [SERVING] = "serving",
        [ENDED] = "ended", [FAILED] = "failed",
    };

    if (strcmp(key, "state") == 0)
        return give_text(value, states[e->state]);
    if (strcmp(key, "error") == 0)
        return give_text(value, e->state == FAILED ? error_text(e->error) : "");
    if (strcmp(key, "from") == 0)
        return give_text(value, e->from);
    if (strcmp(key, "to") == 0)
        return give_text(value, e->to ? e->to : e->address);
    if (strcmp(key, "address") == 0)
        return give_text(value, e->address);
    if (strcmp(key, "port") == 0 && e->port)
        return give_int(value, e->port);
    return strcmp(key, "program") == 0 ? give_int(value, e->program) : ERROR_NOT_FOUND;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    lock(&net_lock);
    Error e = entry_get(entry_of(resource), key, value);
    unlock(&net_lock);
    return e;
}

static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;

    if (*inside)
        return ERROR_NOT_FOUND;
    for (const char *key = entry_of(resource)->keys; *key && e == OK; key += strlen(key) + 1) {
        DbValue value = { 0 };

        if (resource->get(resource, key, &value) != ERROR_NOT_FOUND)
            e = names_add(names, key, NULL);
    }
    return e;
}

/* ---- The folder of one ---- */

static bool has_ended(const Entry *e)
{
    lock(&net_lock);
    bool ended = e->state == ENDED;
    unlock(&net_lock);
    return ended;
}

static Details details_of(const char *name)
{
    return (Details){ .type = strcmp(name, "data") == 0 ? RESOURCE_STREAM : RESOURCE_DATABASE };
}

static bool is_inside(const char *name)
{
    return strcmp(name, "data") == 0 || strcmp(name, "settings") == 0;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    static const char inside_names[][9] = { "data", "settings" };
    Error e = has_ended(entry_of(resource)) ? ERROR_GONE : OK;

    if (e == OK && *inside)
        return is_inside(inside) ? names_add(names, "type", NULL) : ERROR_NOT_FOUND;
    for (int i = 0; i < 2 && e == OK; i++) {
        Details details = details_of(inside_names[i]);

        e = names_add(names, inside_names[i], &details);
    }
    return e;
}

static Error get_in_folder(Resource *resource, const char *key, DbValue *value)
{
    char name[9]; /* "settings" */
    size_t length = strcspn(key, "/");

    if (has_ended(entry_of(resource)))
        return ERROR_GONE;
    if (length >= sizeof name)
        return ERROR_NOT_FOUND;
    memcpy(name, key, length);
    name[length] = '\0';
    const char *field = key[length] ? key + length + 1 : "";
    if (!is_inside(name) || (key[length] && strcmp(field, "type") != 0))
        return ERROR_NOT_FOUND;
    Details details = details_of(name);
    return folder_get(&details, NULL, field, value);
}

/* ---- Users ---- */

void entry_hold(Entry *e)
{
    e->users++;
}

void entry_release(Entry *e)
{
    lock(&net_lock);
    bool last = --e->users == 0;
    unlock(&net_lock);
    if (last)
        entry_free(e);
}

static void close_inside(Resource *resource)
{
    Entry *e = entry_of(resource);

    lock(&net_lock);
    ((Inside *)resource)->open = false;
    unlock(&net_lock);
    entry_release(e);
}

Error entry_opened(Resource *data)
{
    lock(&net_lock);
    Error e = entry_check(entry_of(data));
    unlock(&net_lock);
    return e;
}

void entry_close_data(Resource *data)
{
    entry_end(entry_of(data), false);
    close_inside(data);
}

/* What an open gives. With net_lock. */
static Resource *use(Inside *inside)
{
    if (!inside->open)
        entry_hold(inside->of);
    inside->open = true;
    return &inside->resource;
}

Resource *entry_use_data(Entry *e)
{
    return use(&e->data);
}

/* ---- Making ---- */

bool entry_is_name(const char *name)
{
    return named_is_name(name, strlen(name)) && !strchr(name, ':') &&
           name[strspn(name, "0123456789")] != '\0';
}

bool entry_init(Entry *e, Protocol protocol, const char *name, const char *to)
{
    e->protocol = protocol;
    e->data = (Inside){ { .type = RESOURCE_STREAM, .close = entry_close_data }, e, false };
    e->settings = (Inside){ { .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting,
                              .close = close_inside }, e, false };
    e->folder = (Inside){ { .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder,
                            .close = close_inside }, e, false };
    lock_init(&e->calling);
    e->name = name ? named_copy_text(name, strlen(name)) : mem_alloc(NUMBER_SIZE);
    if (!name && e->name)
        e->name[0] = '\0';
    if (to)
        e->to = named_copy_text(to, strlen(to));
    return e->name && (!to || e->to);
}

void entry_free(Entry *e)
{
    mem_free(e->name);
    mem_free(e->to);
    mem_free(e);
}

/* With net_lock. */
static Entry *find_name(Protocol protocol, const char *name, size_t length)
{
    Entry *e = entries;

    while (e && (e->protocol != protocol || strncmp(e->name, name, length) != 0 || e->name[length]))
        e = e->next;
    return e;
}

static void put_last(Entry *e)
{
    Entry **last = &entries;

    while (*last)
        last = &(*last)->next;
    e->next = NULL;
    *last = e;
}

static void take_out(Entry *e)
{
    Entry **link = &entries;

    while (*link != e)
        link = &(*link)->next;
    *link = e->next;
}

Error entry_add(Entry *e)
{
    if (e->name[0] && find_name(e->protocol, e->name, strlen(e->name)))
        return ERROR_FILE_EXISTS;
    put_last(e);
    entry_hold(e);
    return OK;
}

bool entries_have_room(void)
{
    return entries_count < NET_ENTRIES;
}

bool entry_show(Entry *e)
{
    if (!entries_have_room() && !e->server)
        return false;
    for (unsigned number = 1; !e->name[0]; number++) {
        char name[NUMBER_SIZE];
        int length = snprintf(name, sizeof name, "%u", number);

        if (!find_name(e->protocol, name, (size_t)length))
            strcpy(e->name, name);
    }
    e->id = ++last_id;
    take_out(e);
    put_last(e); /* in the order of id */
    entries_count++;
    net_connections_changed(e->protocol, e->name);
    return true;
}

void entry_set_limit(Entry *e)
{
    e->limit_us = net_now_us() + LIMIT_US;
    net_wake();
}

/* ---- Ending ---- */

/* With net_lock. */
static void leave_list(Entry *e)
{
    take_out(e);
    entry_changed(e);
    if (e->id == 0)
        return;
    entries_count--;
    net_connections_changed(e->protocol, e->name);
    for (Entry *s = entries; s; s = s->next)
        if (s->state == SERVING)
            entry_give_work(s); /* a visitor may have waited for this place */
}

bool entry_end(Entry *e, bool unopened)
{
    lock(&e->calling);
    lock(&net_lock);
    bool ends = e->state != ENDED && !(unopened && e->data.open);
    if (ends)
        e->state = ENDED;
    unlock(&net_lock);
    if (ends) {
        entry_close_driver(e); /* while it is in the list, so that the driver's end is noticed */
        lock(&net_lock);
        leave_list(e);
        unlock(&net_lock);
    }
    unlock(&e->calling);
    if (ends) {
        e->ended(e);
        entry_release(e);
    }
    return ends;
}

/* ---- For the folders ---- */

/* One that programs see, or NULL. With net_lock. */
static Entry *find_shown(Protocol protocol, const char *name, size_t length)
{
    Entry *e = find_name(protocol, name, length);

    return e && e->id != 0 && e->state != ENDED ? e : NULL;
}

bool entry_exists(Protocol protocol, const char *name)
{
    lock(&net_lock);
    bool exists = find_name(protocol, name, strlen(name));
    unlock(&net_lock);
    return exists;
}

Error entry_remove(Protocol protocol, const char *name)
{
    lock(&net_lock);
    Entry *e = find_shown(protocol, name, strlen(name));
    if (e)
        entry_hold(e);
    unlock(&net_lock);
    if (!e)
        return ERROR_FILE_NOT_FOUND;
    entry_end(e, false);
    entry_release(e);
    return OK;
}

/* With net_lock. */
static Error open_data(Entry *e, Resource **resource)
{
    if (e->data.open)
        return ERROR_IN_USE;
    *resource = entry_use_data(e);
    if (e->server) { /* until now nobody had this visitor */
        e->program = process_current();
        resolver_changed(&e->settings.resource, "program");
    }
    return OK;
}

/* With net_lock. rest: what comes after its name. */
static Error open_of(Entry *e, const char *rest, Resource **resource)
{
    if (strcmp(rest, "data") == 0)
        return open_data(e, resource);
    if (!*rest || strcmp(rest, "settings") == 0) {
        *resource = use(*rest ? &e->settings : &e->folder);
        return OK;
    }
    return strncmp(rest, "data/", 5) == 0 || strncmp(rest, "settings/", 9) == 0
               ? ERROR_FILE_NOT_FOLDER : ERROR_FILE_NOT_FOUND;
}

Error entry_open_inside(Protocol protocol, const char *path, Resource **resource)
{
    size_t length = strcspn(path, "/");

    lock(&net_lock);
    Entry *found = find_shown(protocol, path, length);
    Error e = found ? open_of(found, path[length] ? path + length + 1 : "", resource)
                    : ERROR_FILE_NOT_FOUND;
    unlock(&net_lock);
    return e;
}

/* The next one after *last. The names are added without the lock, which others wait for. */
static bool next_name(Protocol protocol, uint64_t *last, bool ports, char *name)
{
    lock(&net_lock);
    const Entry *e = entries;
    while (e && (e->protocol != protocol || e->id <= *last || e->state == ENDED ||
                 (ports && e->state != SERVING)))
        e = e->next;
    if (e) {
        *last = e->id;
        if (ports)
            snprintf(name, NAME_SIZE, "%u", e->port);
        else
            strcpy(name, e->name);
    }
    unlock(&net_lock);
    return e;
}

static Error list_names(Protocol protocol, Names *names, bool ports)
{
    const Details details = { .type = ports ? RESOURCE_STREAM : RESOURCE_FOLDER };
    char *name = mem_alloc(NAME_SIZE);
    uint64_t last = 0;
    Error e = OK;

    if (!name)
        return ERROR_NO_MEMORY;
    while (e == OK && next_name(protocol, &last, ports, name))
        e = names_add(names, name, &details);
    mem_free(name);
    return e;
}

Error entries_list(Protocol protocol, Names *names)
{
    return list_names(protocol, names, false);
}

Error entries_list_ports(Protocol protocol, Names *names)
{
    return list_names(protocol, names, true);
}

/* ---- The thread ---- */

/* Its time is over. The caller is one of its users. */
static void run_late(Entry *e)
{
    if (entry_end(e, true)) {
        log_info("net", "%s ended: nobody opened its data in 30 s", e->name);
        return;
    }
    lock(&net_lock);
    if (e->state == FINDING || e->state == CONNECTING) {
        entry_fail(e, ERROR_TIME_LIMIT);
        entry_give_work(e); /* what it still has in the driver */
    }
    unlock(&net_lock);
}

static void run_work(Entry *e)
{
    lock(&e->calling);
    e->run(e);
    unlock(&e->calling);
}

/* The next one that has something to do, or NULL. *late: its time is over; *next_us: when the next one's is.
 * With net_lock. */
static Entry *next_to_run(bool *late, uint64_t *next_us)
{
    uint64_t now = net_now_us();

    *next_us = UINT64_MAX;
    for (Entry *e = entries; e; e = e->next) {
        *late = e->limit_us && now >= e->limit_us;
        if (e->id != 0 && (e->work || *late))
            return e;
        if (e->limit_us && e->limit_us < *next_us)
            *next_us = e->limit_us;
    }
    return NULL;
}

uint32_t entries_run(void)
{
    uint64_t next_us;
    bool late;
    Entry *e;

    lock(&net_lock);
    while ((e = next_to_run(&late, &next_us))) {
        if (late)
            e->limit_us = 0;
        else
            e->work = false;
        entry_hold(e);
        unlock(&net_lock);
        if (late)
            run_late(e);
        else
            run_work(e);
        entry_release(e);
        lock(&net_lock);
    }
    unlock(&net_lock);
    if (next_us == UINT64_MAX)
        return FOREVER;
    uint64_t now = net_now_us();
    return next_us > now ? (uint32_t)((next_us - now) / 1000 + 1) : 0;
}

/* ---- For the part ---- */

static const char *const state_names[] = {
    [FINDING] = "finding", [CONNECTING] = "connecting", [OPEN] = "open", [SERVING] = "serving",
    [ENDED] = "ended", [FAILED] = "failed", NULL,
};

static const char *const protocol_names[] = { [NET_TCP] = "tcp", [NET_UDP] = "udp", NULL };

static const Value entry_values[] = {
    { "name", VALUE_TEXT_POINTER, .offset = offsetof(Entry, name) },
    { "protocol", VALUE_NAMED, .offset = offsetof(Entry, protocol), .names = protocol_names },
    { "state", VALUE_NAMED, .offset = offsetof(Entry, state), .names = state_names },
    { "from", VALUE_TEXT, .offset = offsetof(Entry, from) },
    { "to", VALUE_TEXT_POINTER, .offset = offsetof(Entry, to) },
    { "port", VALUE_UNSIGNED16, .offset = offsetof(Entry, port), .help = "of a server" },
    { "program", VALUE_INT, .offset = offsetof(Entry, program) },
    { "sent", VALUE_UNSIGNED64, .offset = offsetof(Entry, sent) },
    { "received", VALUE_UNSIGNED64, .offset = offsetof(Entry, received) },
    { "ignored", VALUE_UNSIGNED64, .offset = offsetof(Entry, ignored), .help = "UDP messages of others" },
    { 0 },
};

const Value net_values[] = {
    { "connections", VALUE_LIST, .where = &entries, .next = offsetof(Entry, next),
      .item = entry_values, .help = "those of TCP and UDP; sent and received in bytes" },
    { "connections_open", VALUE_UNSIGNED, .where = &entries_count, .help = "at most 32, with the servers" },
    { "searches", VALUE_UNSIGNED, .where = &searches_count, .help = "names being looked up" },
    { 0 },
};

#include "net/names.h"

#include <string.h>

#include "net/internal.h"
#include "net/search.h"
#include "resolver.h"
#include "resolver/db-memory.h"

#define LIMIT_US (30 * UINT64_C(1000000))

typedef struct Lookup Lookup;
struct Lookup {
    Resource resource; /* first */
    Lookup *next;
    uint64_t end_us; /* when it is given up */
    Error result;    /* ERROR_NOTHING_NOW: still looking. net_lock covers it */
    MemoryDatabase *values; /* with the result OK, and then they don't change */
};

static Lookup *lookups; /* all that are open. net_lock covers it */

/* ---- The values ---- */

/* Takes the item, which can be NULL. False without memory. */
static bool add_item(Node *parent, const char *name, Node *item)
{
    if (item && name)
        item->name = node_text(NULL, name, strlen(name));
    if (item && (!name || item->name) && node_add(NULL, parent, item))
        return true;
    node_free(item);
    return false;
}

static bool add_text(Node *parent, const char *name, const char *text)
{
    Node *item = node_create(NULL, DB_TEXT);

    if (item && !(item->text = node_text(NULL, text, strlen(text)))) {
        node_free(item);
        return false;
    }
    return add_item(parent, name, item);
}

static bool add_addresses(Node *root, const NetworkAddress *addresses, unsigned count)
{
    char text[ADDRESS_SIZE];

    if (!add_item(root, "addresses", node_create(NULL, DB_LIST)))
        return false;
    for (unsigned i = 0; i < count; i++) {
        NetworkAddress address = addresses[i];

        address.port = 0; /* so that the text has none */
        address_to_text(&address, text);
        if (!add_text(root->items[0], NULL, text))
            return false;
    }
    return true;
}

static Error make_values(Lookup *l, const SearchAnswer *found)
{
    Node *root = node_create(NULL, DB_OBJECT);

    if (!root)
        return ERROR_NO_MEMORY;
    if (!(found->name ? add_text(root, "name", found->name)
                      : add_addresses(root, found->list, found->count))) {
        node_free(root);
        return ERROR_NO_MEMORY;
    }
    l->values = db_memory_create(root);
    return l->values ? OK : ERROR_NO_MEMORY;
}

/* ---- Looking up ---- */

/* With net_lock. */
static void lookup_done(void *owner, Error e, const SearchAnswer *found)
{
    Lookup *l = owner;

    if (l->result != ERROR_NOTHING_NOW)
        return; /* it took too long */
    if (e == OK && found->name && !host_is_name(found->name))
        e = ERROR_NETWORK_NOT_FOUND; /* anybody can put any text in the name of an address */
    l->result = e == OK ? make_values(l, found) : e;
    resolver_ready(&l->resource);
}

uint32_t names_run(void)
{
    uint64_t now = net_now_us(), next = UINT64_MAX;

    lock(&net_lock);
    for (Lookup *l = lookups; l; l = l->next) {
        if (l->result != ERROR_NOTHING_NOW)
            continue;
        if (l->end_us <= now) {
            l->result = ERROR_TIME_LIMIT; /* the search is cancelled by the close, which follows */
            resolver_ready(&l->resource);
        } else if (l->end_us < next) {
            next = l->end_us;
        }
    }
    unlock(&net_lock);
    return next == UINT64_MAX ? FOREVER : (uint32_t)((next - now) / 1000 + 1);
}

/* ---- The resource ---- */

static Error lookup_opened(Resource *resource)
{
    lock(&net_lock);
    Error e = ((Lookup *)resource)->result;
    unlock(&net_lock);
    return e;
}

static Error list_values(Resource *resource, const char *inside, Names *names)
{
    return db_memory_list(((Lookup *)resource)->values, inside, names);
}

static Error get_value(Resource *resource, const char *key, DbValue *value)
{
    return db_memory_get(((Lookup *)resource)->values, key, value);
}

static void close_lookup(Resource *resource)
{
    Lookup *l = (Lookup *)resource, **link = &lookups;

    search_cancel(l);
    lock(&net_lock);
    while (*link != l)
        link = &(*link)->next;
    *link = l->next;
    unlock(&net_lock);
    if (l->values)
        db_memory_free(l->values);
    mem_free(l);
}

/* Asks the network, or answers at once for this computer. */
static Error start_lookup(Lookup *l, const char *text, const Destination *to)
{
    SearchAnswer answer = { 0 };

    if (to->host[0])
        return search_start(to->host, l, lookup_done);
    if (host_is_localhost(text)) {
        answer.list = &to->address;
        answer.count = 1;
    } else if (address_is_this_computer(&to->address)) {
        answer.name = "localhost";
    } else {
        return search_start_name(&to->address, l, lookup_done);
    }
    lock(&net_lock);
    lookup_done(l, OK, &answer);
    unlock(&net_lock);
    return OK;
}

Error names_open(const char *text, Resource **resource)
{
    Destination to;

    if (!host_from_text(text, &to))
        return ERROR_FILE_BAD_NAME;
    bool here = !to.host[0] && address_is_this_computer(&to.address);
    Error e = here ? OK : net_check(&to);
    if (e != OK)
        return e;
    Lookup *l = mem_alloc(sizeof *l);
    if (!l)
        return ERROR_NO_MEMORY;
    *l = (Lookup){ .resource = { .type = RESOURCE_DATABASE, .opened = lookup_opened, .list = list_values,
                                 .get = get_value, .close = close_lookup },
                   .end_us = net_now_us() + LIMIT_US,
                   .result = ERROR_NOTHING_NOW };
    lock(&net_lock);
    l->next = lookups;
    lookups = l;
    unlock(&net_lock);
    e = start_lookup(l, text, &to); /* it wakes the thread, which then sees when to give this one up */
    if (e != OK) {
        close_lookup(&l->resource);
        return e;
    }
    *resource = &l->resource;
    return OK;
}

#include "net/search.h"

#include <string.h>

#include "net/internal.h"

#define ADDRESSES 8 /* of one name; the rest is left out */

typedef struct Search Search;
struct Search {
    void *owner;
    SearchDone *done;
    void *driver_owner;
    bool running; /* the driver has it, or is getting it */
    bool in_call; /* the driver is reading `name`, so who made the call frees this */
    bool ended;   /* during that call */
    Search *next;
    NetworkAddress address; /* whose name is looked for, if `name` is "" */
    char name[];
};

unsigned searches_count;
static Lock calling; /* held around the driver's calls for searches */
/* net_lock covers these. */
static Search *searches; /* in the order they were asked for */
static unsigned ends;    /* how many the driver has given back: then it may take another */

void searches_init(void)
{
    lock_init(&calling);
}

/* ---- The list. With net_lock ---- */

static void take_out(Search *s)
{
    Search **link = &searches;

    while (*link != s)
        link = &(*link)->next;
    *link = s->next;
    searches_count--;
    ends += s->running;
    net_wake();
}

static Search *find(const void *driver_owner)
{
    Search *s = searches;

    while (s && (!s->running || s->driver_owner != driver_owner))
        s = s->next;
    return s;
}

static void copy_kind(bool v6, const NetworkAddress *list, unsigned count, NetworkAddress *to,
                      unsigned *used)
{
    for (unsigned i = 0; i < count && *used < ADDRESSES; i++)
        if (list[i].v6 == v6)
            to[(*used)++] = list[i];
}

static void finish(Search *s, Error e, const SearchAnswer *answer)
{
    take_out(s);
    s->done(s->owner, e, answer);
    s->ended = true;
    if (!s->in_call)
        mem_free(s);
}

static void fail(Search *s, Error e)
{
    finish(s, e, &(SearchAnswer){ 0 });
}

/* ---- For who searches ---- */

/* name: "" to look for the one of the address. */
static Error start(const char *name, const NetworkAddress *address, void *owner, SearchDone *done)
{
    size_t size = strlen(name) + 1;
    Search *s = mem_alloc(sizeof *s + size), **last = &searches;

    if (!s)
        return ERROR_NO_MEMORY;
    *s = (Search){ .owner = owner, .done = done, .address = *address };
    memcpy(s->name, name, size);
    lock(&net_lock);
    while (*last)
        last = &(*last)->next;
    *last = s;
    searches_count++;
    net_wake();
    unlock(&net_lock);
    return OK;
}

Error search_start(const char *name, void *owner, SearchDone *done)
{
    return start(name, &(NetworkAddress){ 0 }, owner, done);
}

Error search_start_name(const NetworkAddress *address, void *owner, SearchDone *done)
{
    return start("", address, owner, done);
}

void search_cancel(const void *owner)
{
    Device *d;

    lock(&calling);
    lock(&net_lock);
    Search *s = searches;
    while (s && s->owner != owner)
        s = s->next;
    if (s)
        take_out(s);
    bool tell = s && s->running && net_begin_locked(&d) == OK;
    unlock(&net_lock);
    if (tell) {
        network_cancel(d, s->driver_owner);
        net_end(d);
        net_wake(); /* only now has the driver room for another one */
    }
    unlock(&calling);
    mem_free(s);
}

/* ---- The driver's side ---- */

void search_found(const void *driver_owner, Error e, const NetworkAddress *list, unsigned count)
{
    NetworkAddress sorted[ADDRESSES];
    unsigned used = 0;

    if (e == OK) {
        copy_kind(false, list, count, sorted, &used);
        copy_kind(true, list, count, sorted, &used);
        if (used == 0)
            e = ERROR_NETWORK_NOT_FOUND;
    }
    lock(&net_lock);
    Search *s = find(driver_owner);
    if (s)
        finish(s, e, &(SearchAnswer){ .list = sorted, .count = used });
    unlock(&net_lock);
}

void search_found_name(const void *driver_owner, Error e, const char *name)
{
    lock(&net_lock);
    Search *s = find(driver_owner);
    if (s)
        finish(s, e, &(SearchAnswer){ .name = name });
    unlock(&net_lock);
}

void searches_lost(void)
{
    while (searches)
        fail(searches, ERROR_NETWORK_CONNECTION_LOST);
}

/* The first one that waits, or NULL. others: does the driver have any? With net_lock. */
static Search *next_waiting(bool *others)
{
    Search *waiting = NULL;

    *others = false;
    for (Search *s = searches; s; s = s->next)
        if (s->running)
            *others = true;
        else if (!waiting)
            waiting = s;
    return waiting;
}

/* Gives one to the driver. False: there is none, or it must wait. With `calling`, so none is cancelled. */
static bool run_next(void)
{
    bool others, goes_on = true;
    Device *d;

    lock(&net_lock);
    Search *s = next_waiting(&others);
    Error e = s ? net_begin_locked(&d) : ERROR_GONE;
    if (!s || e != OK) {
        if (s)
            fail(s, ERROR_NETWORK_CONNECTION_LOST);
        unlock(&net_lock);
        return s != NULL;
    }
    void *driver_owner = s->driver_owner = net_new_owner();
    unsigned ends_before = ends;
    s->running = s->in_call = true;
    unlock(&net_lock);

    e = s->name[0] ? network_find_address(d, s->name, driver_owner)
                   : network_find_name(d, &s->address, driver_owner);
    net_end(d);

    lock(&net_lock);
    s->in_call = false;
    if (s->ended) {
        mem_free(s);
    } else if (e == ERROR_NO_MEMORY) {
        s->running = false;
        next_waiting(&others);
        if (others)
            goes_on = false; /* the end of one of them wakes the thread */
        else if (ends == ends_before)
            fail(s, e);
    } else if (e != OK) {
        fail(s, e);
    }
    unlock(&net_lock);
    return goes_on;
}

void searches_run(void)
{
    lock(&calling);
    while (run_next())
        ;
    unlock(&calling);
}

/* What is in a folder `connections` of /net, a connection or a server, of TCP or UDP: its name, its `data` and
 * `settings`, how long it lives, and the driver's side of it. What `data` does is of connection.c, server.c and
 * udp.c. */
#ifndef NET_ENTRY_H
#define NET_ENTRY_H

#include "devices/network.h"
#include "net/address.h"
#include "net/internal.h"
#include "net/search.h"
#include "part.h"
#include "resolver/resource.h"

typedef enum { FINDING, CONNECTING, OPEN, SERVING, ENDED, FAILED } EntryState;

typedef struct Entry Entry;

/* What the resolver gets, for each of the three. */
typedef struct {
    Resource resource; /* first */
    Entry *of;
    bool open;
} Inside;

/* The first member of a connection or server. */
struct Entry {
    Protocol protocol;
    Inside data, settings, folder;
    Entry *next;     /* in the list, which it leaves when it ends */
    uint64_t id;     /* the list is in this order. 0: not shown yet */
    unsigned users;  /* the list, the resources that are open, and who works on it. 0: freed */
    const char *keys; /* of `settings`, each with its zero, and an empty one at the end */

    /* Held during the driver's calls about it, so that none is made for one that is being closed. Never taken in
     * an event, nor with another one's. */
    Lock calling;
    void (*run)(Entry *);   /* the thread, with `calling`: `work` was asked for */
    void (*ended)(Entry *); /* it has left the list. Without locks */
    SearchDone *found;      /* of a connection: the addresses of `to` are known, or why not */
    void (*wake)(Entry *);  /* the others that wait for it, besides `data`. With net_lock; or NULL */

    /* net_lock covers the rest. */
    EntryState state;
    Error error;               /* FAILED: why */
    NetworkConnection *driver; /* the driver's. NULL: none, or it went away with its driver */
    void *owner;               /* its number for the driver */
    bool work;                 /* for the thread */
    bool room, room_came;      /* a write may work; and the driver has said so since it was made false */
    uint64_t limit_us; /* when it ends if nobody has opened `data`, or fails if it is still connecting. 0: never */
    Entry *server;     /* of a visitor, until the server is closed */
    int program;
    NetworkAddress own;      /* where the program wants it on this computer. Set before it is in the list */
    bool has_own;            /* of a TCP connection: false is any address and port */
    uint16_t port;           /* of a server */
    uint16_t to_port;        /* of a connection */
    uint64_t sent, received; /* bytes */
    uint64_t ignored;        /* UDP: messages of others than `to` */
    char *name;
    char *to;                                       /* as the program wrote it, or NULL */
    char from[ADDRESS_SIZE], address[ADDRESS_SIZE]; /* "": not known yet */
};

#define NET_ENTRIES 32 /* at most, in the whole computer */

extern Entry *entries;         /* the first of all. Covered by net_lock */
extern unsigned entries_count; /* those that are shown. Covered by net_lock */

/* ---- Making one ---- */

/* May a program give this name? With only digits they are the kernel's, and with a ":" they are addresses. */
bool entry_is_name(const char *name);

/* Fills in memory that is all 0, with a `settings` that is only read. name: NULL for a number. False without memory: then entry_free. */
bool entry_init(Entry *e, Protocol protocol, const char *name, const char *to);
void entry_free(Entry *e);

/* Puts it in the list, where the driver's events find it, but programs don't: it has no number yet.
 * ERROR_FILE_EXISTS. With net_lock. */
Error entry_add(Entry *e);

/* From now on programs see it. False: there are too many, never for a visitor, since the driver has accepted it.
 * With net_lock. */
bool entry_show(Entry *e);

/* Is there room for one more? With net_lock. */
bool entries_have_room(void);

/* From now on it ends in 30 s, if nobody opens `data` before. With net_lock. */
void entry_set_limit(Entry *e);

/* Opens its `data`, for who has just made it. With net_lock. */
Resource *entry_use_data(Entry *e);

/* ---- States. With net_lock ---- */

/* Who waits to read or write looks again. */
void entry_wake(Entry *e);

/* The same, and who is subscribed to its `settings`. */
void entry_changed(Entry *e);
void entry_fail(Entry *e, Error error);
void entry_give_work(Entry *e);

/* Whose number this is, or NULL. */
Entry *entry_find_owner(const void *owner);

/* Who serves this port, or NULL. */
Entry *entry_find_server(Protocol protocol, uint16_t port);

/* The visitor of this server that comes after another one, NULL for the first; or NULL. */
Entry *entry_next_visitor(const Entry *after, const Entry *server);

/* ---- The driver's side ---- */

/* The driver's connection, for one call, which net_end ends; or NULL if it can't be made. With net_lock. */
NetworkConnection *entry_begin_call(Entry *e, Device **d);

/* The same for a call that sends or receives, without net_lock. When it gives an error there is no call. */
Error entry_begin_data(Entry *e, NetworkConnection **driver, Device **d);

/* With `calling`, without net_lock. */
void entry_close_driver(Entry *e);

/* The driver's events, with the owner that it was given. */
void entry_has_data(const void *owner);
void entry_has_room(const void *owner);

/* The driver is gone, with all of them. With net_lock. */
void entries_lost(void);

/* ---- Ending. Without locks ---- */

/* It ends and leaves the list; who has something of it open gets ERROR_GONE. unopened: only if nobody has
 * opened `data`. False: it didn't, or had ended. The caller must be one of its users. */
bool entry_end(Entry *e, bool unopened);

/* One user more, with net_lock, and one less, without. */
void entry_hold(Entry *e);
void entry_release(Entry *e);

/* The `opened` and `close` of its `data`. */
Error entry_opened(Resource *data);
void entry_close_data(Resource *data);

/* ---- For the folders ---- */

bool entry_exists(Protocol protocol, const char *name);

/* ERROR_FILE_NOT_FOUND. */
Error entry_remove(Protocol protocol, const char *name);

/* What is at "7", "7/data" or "7/settings". ERROR_FILE_NOT_FOUND; ERROR_IN_USE: `data` opens only once. */
Error entry_open_inside(Protocol protocol, const char *path, Resource **resource);

/* The names of all. */
Error entries_list(Protocol protocol, Names *names);

/* The ports of the servers. */
Error entries_list_ports(Protocol protocol, Names *names);

/* The thread `net`: does the work of each, and ends those whose time is over. Returns how long it may sleep. */
uint32_t entries_run(void);

/* ---- */

static inline Entry *entry_of(Resource *resource)
{
    return ((Inside *)resource)->of;
}

/* Why nothing can be sent or received, or OK. With net_lock. */
Error entry_check(const Entry *e);

/* A value of `settings` that both have. "to" of a visitor is its address. With net_lock. */
Error entry_get(const Entry *e, const char *key, DbValue *value);

/* For the list of all in the part `net`. */
extern const Value entry_values[];

#endif

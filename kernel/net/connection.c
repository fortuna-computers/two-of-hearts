#include "net/connection.h"

#include <stdio.h>
#include <string.h>

#include "net/address.h"
#include "net/internal.h"
#include "net/search.h"
#include "process.h"
#include "resolver.h"
#include "resolver/folder.h"

#define CONNECTIONS 32
#define ADDRESSES 8  /* of one name, that are tried */
#define NAME_TEXT 12 /* a number */
#define INTERFACES 4 /* that a driver may have */

typedef enum { FINDING, CONNECTING, OPEN, ENDED, FAILED } State;

typedef struct Connection Connection;

/* What the resolver gets, for each of the three. */
typedef struct {
    Resource resource; /* first */
    Connection *of;
    bool open;
} Inside;

struct Connection {
    Inside data, settings, folder;
    Connection *next; /* in the list, which it leaves when `data` is closed */
    uint64_t id;      /* the list is in this order */
    unsigned users;   /* the resources that are open, and the thread `net` while it works on it. 0: freed */

    /* Held during the driver's calls about it, so that none is made for one that is being closed. Never taken in
     * an event. */
    Lock calling;
    bool has_byte; /* one that was received only to learn whether there was something. With `calling` */
    uint8_t byte;

    /* net_lock covers the rest. */
    State state;
    Error error;               /* FAILED: why */
    NetworkConnection *driver; /* the driver's. NULL: none, or it went away with its driver */
    void *owner;               /* its number for the driver: another one for each address */
    Error result;              /* CONNECTING: of the address being tried. ERROR_NOTHING_NOW: not yet */
    bool work;                 /* for the thread */
    bool room;                 /* a write may work */
    NetworkAddress addresses[ADDRESSES];
    unsigned address_count, next_address;
    uint16_t port;
    int program;
    uint64_t sent, received; /* bytes */
    char name[NAME_TEXT];
    char from[ADDRESS_SIZE], address[ADDRESS_SIZE]; /* "": not known yet */
    char to[]; /* as the program wrote it */
};

static Connection *connections;
static unsigned connections_open; /* in the list */
static uint64_t last_id;

static Connection *connection_of(Resource *resource)
{
    return ((Inside *)resource)->of;
}

/* ---- States. With net_lock ---- */

static void state_changed(Connection *c)
{
    resolver_ready(&c->data.resource);
    resolver_changed(&c->settings.resource, "");
}

static void fail(Connection *c, Error e)
{
    c->state = FAILED;
    c->error = e;
    state_changed(c);
}

static void give_work(Connection *c)
{
    c->work = true;
    net_wake();
}

static Connection *find_owner(const void *owner)
{
    Connection *c = connections;

    while (c && (!c->owner || c->owner != owner))
        c = c->next;
    return c;
}

static bool leave(Connection *c)
{
    return --c->users == 0;
}

/* ---- Events ---- */

void connection_connected(const void *owner)
{
    lock(&net_lock);
    Connection *c = find_owner(owner);
    if (c && c->state == CONNECTING) {
        c->result = OK;
        give_work(c);
    }
    unlock(&net_lock);
}

void connection_has_data(const void *owner)
{
    lock(&net_lock);
    Connection *c = find_owner(owner);
    if (c)
        resolver_ready(&c->data.resource);
    unlock(&net_lock);
}

void connection_has_room(const void *owner)
{
    lock(&net_lock);
    Connection *c = find_owner(owner);
    if (c) {
        c->room = true;
        resolver_ready(&c->data.resource);
    }
    unlock(&net_lock);
}

void connection_failed(const void *owner, Error e)
{
    lock(&net_lock);
    Connection *c = find_owner(owner);
    if (c && c->state == CONNECTING) {
        c->result = e;
        give_work(c);
    } else if (c && c->state == OPEN) {
        fail(c, e);
    }
    unlock(&net_lock);
}

void connections_lost(void)
{
    for (Connection *c = connections; c; c = c->next) {
        c->driver = NULL;
        c->owner = NULL;
        if (c->state != FAILED && c->state != ENDED)
            fail(c, ERROR_NETWORK_CONNECTION_LOST);
    }
}

/* ---- Connecting: the thread, with `calling` ---- */

/* The driver's connection, for one call, or NULL if it can't be made. With net_lock. */
static NetworkConnection *begin_call(Connection *c, Device **d)
{
    return c->driver && net_begin_locked(d) == OK ? c->driver : NULL;
}

/* Without net_lock. */
static void close_driver(Connection *c)
{
    Device *d;

    lock(&net_lock);
    NetworkConnection *driver = begin_call(c, &d);
    c->driver = NULL;
    c->owner = NULL;
    unlock(&net_lock);
    if (driver) {
        network_close(d, driver);
        net_end(d);
    }
}

/* The addresses are known. With net_lock. */
static void start_connecting(Connection *c)
{
    c->state = CONNECTING;
    c->result = ERROR_NETWORK_NOT_FOUND; /* of none yet: the thread tries the first */
    give_work(c);
}

static void addresses_found(void *owner, Error e, const NetworkAddress *list, unsigned count)
{
    Connection *c = owner;

    if (c->state != FINDING)
        return;
    if (e != OK) {
        fail(c, e);
        return;
    }
    c->address_count = count < ADDRESSES ? count : ADDRESSES;
    for (unsigned i = 0; i < c->address_count; i++) {
        c->addresses[i] = list[i];
        c->addresses[i].port = c->port;
    }
    start_connecting(c);
}

/* False: there is no other address, or it isn't connecting any more. With net_lock. */
static bool take_address(Connection *c, NetworkAddress *to)
{
    if (c->state != CONNECTING)
        return false;
    if (c->next_address == c->address_count) {
        fail(c, c->result);
        return false;
    }
    *to = c->addresses[c->next_address++];
    address_to_text(to, c->address);
    c->owner = net_new_owner();
    c->result = ERROR_NOTHING_NOW;
    return true;
}

static void try_next_address(Connection *c)
{
    NetworkConnection *driver = NULL;
    NetworkAddress to;
    Device *d;
    Error e;

    close_driver(c);
    do {
        lock(&net_lock);
        bool taken = take_address(c, &to);
        void *owner = c->owner;
        e = taken ? net_begin_locked(&d) : OK;
        if (taken && e != OK)
            fail(c, ERROR_NETWORK_CONNECTION_LOST);
        unlock(&net_lock);
        if (!taken || e != OK)
            return;

        e = network_connect(d, &to, owner, &driver);
        lock(&net_lock);
        if (c->owner != owner) /* the driver went away meanwhile */
            e = OK;
        else if (e == OK)
            c->driver = driver; /* its events may have come already */
        else
            c->result = e;
        unlock(&net_lock);
        net_end(d);
    } while (e != OK);
}

static void finish_connecting(Connection *c)
{
    NetworkAddress from;
    Device *d;

    lock(&net_lock);
    NetworkConnection *driver = begin_call(c, &d);
    unlock(&net_lock);
    if (!driver)
        return; /* it is stopping, and will soon tell so */
    Error e = network_local_address(d, driver, &from);
    net_end(d);
    lock(&net_lock);
    if (c->state == CONNECTING && c->result == OK) { /* still */
        if (e == OK)
            address_to_text(&from, c->from);
        c->state = OPEN;
        c->room = true;
        state_changed(c);
    }
    unlock(&net_lock);
}

static void go_on(Connection *c)
{
    lock(&c->calling);
    lock(&net_lock);
    State state = c->state;
    Error result = c->result;
    unlock(&net_lock);
    if (state == CONNECTING && result == OK)
        finish_connecting(c);
    else if (state == CONNECTING && result != ERROR_NOTHING_NOW)
        try_next_address(c);
    unlock(&c->calling);
}

void connections_run(void)
{
    lock(&net_lock);
    for (Connection *c = connections; c;) {
        if (!c->work) {
            c = c->next;
            continue;
        }
        c->work = false;
        c->users++;
        unlock(&net_lock);
        go_on(c);
        lock(&net_lock);
        if (leave(c))
            mem_free(c);
        c = connections; /* the list may be another one now */
    }
    unlock(&net_lock);
}

/* ---- `data` ---- */

/* Why nothing can be sent or received, or OK. With net_lock. */
static Error check_open(const Connection *c)
{
    switch (c->state) {
    case OPEN: return OK;
    case FAILED: return c->error;
    case ENDED: return ERROR_GONE;
    default: return ERROR_NOTHING_NOW;
    }
}

static Error data_opened(Resource *resource)
{
    Connection *c = connection_of(resource);

    lock(&net_lock);
    Error e = check_open(c);
    unlock(&net_lock);
    return e;
}

static Error begin_data_call(Connection *c, NetworkConnection **driver, Device **d)
{
    lock(&net_lock);
    Error e = check_open(c);
    if (e == OK) {
        *driver = begin_call(c, d);
        if (!*driver) { /* it is stopping, and will soon tell so */
            e = ERROR_NETWORK_CONNECTION_LOST;
            fail(c, e);
        }
    }
    unlock(&net_lock);
    return e;
}

/* After the call; count: what it sent or received, in *total. Gives the error for the resolver. */
static Error end_data_call(Connection *c, Device *d, Error e, size_t count, uint64_t *total)
{
    net_end(d);
    lock(&net_lock);
    if (e == OK)
        *total += count;
    if (e == ERROR_NETWORK_CONNECTION_LOST && c->state == OPEN)
        fail(c, e);
    unlock(&net_lock);
    return e == ERROR_NETWORK_TRY_LATER ? ERROR_NOTHING_NOW : e;
}

/* With `calling`; at least 1 byte. */
static Error receive(Connection *c, void *to, size_t size, size_t *got)
{
    NetworkConnection *driver;
    Device *d;
    Error e = begin_data_call(c, &driver, &d);

    *got = 0;
    if (e != OK)
        return e;
    e = network_receive(d, driver, to, size, got);
    e = end_data_call(c, d, e, *got, &c->received);
    return e == OK && *got == 0 ? ERROR_STREAM_END : e;
}

/* Is there something to read? The driver can only tell by giving it. With `calling`. */
static Error look_for_byte(Connection *c)
{
    if (c->has_byte)
        return data_opened(&c->data.resource);
    Error e = receive(c, &c->byte, 1, &(size_t){ 0 });
    c->has_byte = e == OK;
    return e;
}

static Error read_data(Resource *resource, uint64_t *position, void *to, size_t size, size_t *got,
                       char *sender)
{
    Connection *c = connection_of(resource);
    size_t more = 0;
    Error e;

    (void)position;
    (void)sender;
    *got = 0;
    lock(&c->calling);
    if (!to) {
        e = look_for_byte(c);
    } else if (size == 0) {
        e = data_opened(resource);
    } else if (!c->has_byte) {
        e = receive(c, to, size, got);
    } else {
        e = data_opened(resource);
        if (e == OK) {
            *(uint8_t *)to = c->byte;
            c->has_byte = false;
            if (size > 1) /* an error of this one comes again with the next read */
                receive(c, (uint8_t *)to + 1, size - 1, &more);
            *got = 1 + more;
        }
    }
    unlock(&c->calling);
    return e;
}

static Error send(Connection *c, const void *from, size_t size, size_t *written)
{
    NetworkConnection *driver;
    Device *d;
    Error e = begin_data_call(c, &driver, &d);

    if (e != OK)
        return e;
    lock(&net_lock);
    c->room = false; /* before the call, since the event that says there is room may come before its end */
    unlock(&net_lock);
    e = network_send(d, driver, from, size, written);
    e = end_data_call(c, d, e, *written, &c->sent);
    if (e != OK)
        return e;
    if (*written == 0)
        return ERROR_NOTHING_NOW;
    lock(&net_lock);
    c->room = true;
    unlock(&net_lock);
    return OK;
}

static Error write_data(Resource *resource, const void *from, size_t size, size_t *written)
{
    Connection *c = connection_of(resource);
    Error e;

    *written = 0;
    if (from && size > 0) {
        lock(&c->calling);
        e = send(c, from, size, written);
        unlock(&c->calling);
        return e;
    }
    lock(&net_lock);
    e = check_open(c);
    if (e == OK && !from && !c->room)
        e = ERROR_NOTHING_NOW;
    unlock(&net_lock);
    return e;
}

/* ---- `settings` ---- */

static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    static const char keys[][10] = { "state", "error", "from", "to", "address", "program", "keepalive",
                                     "no_delay", "sending" };
    Error e = OK;

    if (*inside)
        return ERROR_NOT_FOUND;
    for (size_t i = 0; i < sizeof keys / sizeof keys[0] && e == OK; i++) {
        DbValue value = { 0 };

        if (resource->get(resource, keys[i], &value) != ERROR_NOT_FOUND)
            e = names_add(names, keys[i], NULL);
    }
    return e;
}

static Error give_bool(DbValue *value, bool boolean)
{
    value->type = DB_BOOL;
    value->boolean = boolean;
    return OK;
}

static Error give_text(DbValue *value, const char *text)
{
    return *text ? db_value_set_text(value, text) : ERROR_NOT_FOUND;
}

/* With net_lock. */
static Error get_value(const Connection *c, const char *key, DbValue *value)
{
    static const char states[][11] = {
        [FINDING] = "connecting", [CONNECTING] = "connecting", [OPEN] = "open", [ENDED] = "ended",
        [FAILED] = "failed",
    };

    if (strcmp(key, "state") == 0)
        return give_text(value, states[c->state]);
    if (strcmp(key, "error") == 0)
        return give_text(value, c->state == FAILED ? error_text(c->error) : "");
    if (strcmp(key, "from") == 0)
        return give_text(value, c->from);
    if (strcmp(key, "to") == 0)
        return give_text(value, c->to);
    if (strcmp(key, "address") == 0)
        return give_text(value, c->address);
    if (strcmp(key, "program") == 0) {
        value->type = DB_INT;
        value->integer = c->program;
        return OK;
    }
    if (strcmp(key, "keepalive") == 0 || strcmp(key, "no_delay") == 0)
        return give_bool(value, false);
    if (strcmp(key, "sending") == 0)
        return give_bool(value, c->state != ENDED);
    return ERROR_NOT_FOUND;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    lock(&net_lock);
    Error e = get_value(connection_of(resource), key, value);
    unlock(&net_lock);
    return e;
}

/* ---- The folder of one ---- */

static bool is_listed(const Connection *c)
{
    lock(&net_lock);
    bool listed = c->state != ENDED;
    unlock(&net_lock);
    return listed;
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
    Error e = is_listed(connection_of(resource)) ? OK : ERROR_GONE;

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

    if (!is_listed(connection_of(resource)))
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

/* ---- Making, opening and closing. The resolver calls these one at a time ---- */

static void release(Connection *c)
{
    lock(&net_lock);
    bool last = leave(c);
    unlock(&net_lock);
    if (last)
        mem_free(c);
}

static void close_inside(Resource *resource)
{
    Connection *c = connection_of(resource);

    if (resource == &c->settings.resource)
        c->settings.open = false;
    else
        c->folder.open = false;
    release(c);
}

/* The connection ends, and leaves the list. */
static void close_data(Resource *resource)
{
    Connection *c = connection_of(resource), **link = &connections;

    lock(&c->calling);
    lock(&net_lock);
    c->state = ENDED;
    unlock(&net_lock);
    search_cancel(c);
    close_driver(c); /* while it is in the list, so that the driver's end is noticed */
    lock(&net_lock);
    while (*link != c)
        link = &(*link)->next;
    *link = c->next;
    connections_open--;
    state_changed(c);
    net_connections_changed(c->name);
    unlock(&net_lock);
    unlock(&c->calling);
    release(c);
}

/* What an open gives. */
static Resource *use(Inside *inside)
{
    lock(&net_lock);
    if (!inside->open)
        inside->of->users++;
    inside->open = true;
    unlock(&net_lock);
    return &inside->resource;
}

/* With `data` open: the thread may work on it as soon as it is in the list. */
static Connection *create(const char *to, uint16_t port)
{
    size_t size = strlen(to) + 1;
    Connection *c = mem_alloc(sizeof *c + size);

    if (!c)
        return NULL;
    memset(c, 0, sizeof *c);
    c->data = (Inside){ { .type = RESOURCE_STREAM, .opened = data_opened, .read = read_data,
                          .write = write_data, .close = close_data }, c, true };
    c->users = 1;
    c->settings = (Inside){ { .type = RESOURCE_DATABASE, .list = list_settings, .get = get_setting,
                              .close = close_inside }, c, false };
    c->folder = (Inside){ { .type = RESOURCE_FOLDER, .list = list_folder, .get = get_in_folder,
                            .close = close_inside }, c, false };
    lock_init(&c->calling);
    c->port = port;
    c->program = process_current();
    memcpy(c->to, to, size);
    return c;
}

static Connection *find_name(const char *name, size_t length)
{
    Connection *c = connections;

    while (c && (strncmp(c->name, name, length) != 0 || c->name[length]))
        c = c->next;
    return c;
}

/* With net_lock. False: there are too many. */
static bool put_in_list(Connection *c)
{
    Connection **last = &connections;

    if (connections_open == CONNECTIONS)
        return false;
    for (unsigned number = 1; !c->name[0] || find_name(c->name, strlen(c->name)); number++)
        snprintf(c->name, sizeof c->name, "%u", number);
    c->id = ++last_id;
    while (*last)
        last = &(*last)->next;
    *last = c;
    connections_open++;
    net_connections_changed(c->name);
    return true;
}

/* Is there a way to get there? */
static Error check_network(const Destination *to)
{
    NetworkInterface list[INTERFACES];
    unsigned count = 0;
    Device *d;

    if (net_begin(&d) != OK)
        return ERROR_NETWORK_NONE;
    bool here = !to->host[0] && address_is_this_computer(&to->address);
    Error e = here ? OK : network_interfaces(d, list, INTERFACES, &count);
    net_end(d);
    if (here || e != OK)
        return e;
    for (unsigned i = 0; i < count && i < INTERFACES; i++)
        if (list[i].connected)
            return OK;
    return ERROR_NETWORK_NONE;
}

Error connection_open_new(const char *text, Resource **data)
{
    Destination to;

    if (!destination_from_text(text, &to))
        return ERROR_FILE_BAD_NAME;
    Error e = check_network(&to);
    if (e != OK)
        return e;
    Connection *c = create(text, to.address.port);
    if (!c)
        return ERROR_NO_MEMORY;
    lock(&net_lock);
    bool listed = put_in_list(c);
    if (listed && !to.host[0]) {
        c->addresses[0] = to.address;
        c->address_count = 1;
        start_connecting(c);
    }
    unlock(&net_lock);
    if (!listed) {
        mem_free(c);
        return ERROR_NO_MEMORY;
    }
    *data = &c->data.resource;
    if (to.host[0])
        e = search_start(to.host, c, addresses_found);
    if (e != OK)
        close_data(*data);
    return e;
}

Error connection_open_inside(const char *path, Resource **resource)
{
    size_t length = strcspn(path, "/");
    const char *rest = path[length] ? path + length + 1 : "";

    lock(&net_lock);
    Connection *c = find_name(path, length);
    unlock(&net_lock);
    if (!c)
        return ERROR_FILE_NOT_FOUND;
    if (!*rest) {
        *resource = use(&c->folder);
        return OK;
    }
    if (strcmp(rest, "data") == 0)
        return ERROR_IN_USE; /* whoever made it has it */
    if (strcmp(rest, "settings") == 0) {
        *resource = use(&c->settings);
        return OK;
    }
    return strncmp(rest, "data/", 5) == 0 || strncmp(rest, "settings/", 9) == 0
               ? ERROR_FILE_NOT_FOLDER : ERROR_FILE_NOT_FOUND;
}

/* The next one after *last. The names are added without the lock, which others wait for. */
static bool next_name(uint64_t *last, char name[NAME_TEXT])
{
    lock(&net_lock);
    const Connection *c = connections;
    while (c && c->id <= *last)
        c = c->next;
    if (c) {
        *last = c->id;
        strcpy(name, c->name);
    }
    unlock(&net_lock);
    return c;
}

Error connections_list(Names *names)
{
    static const Details details = { .type = RESOURCE_FOLDER };
    char name[NAME_TEXT];
    uint64_t last = 0;
    Error e = OK;

    while (e == OK && next_name(&last, name))
        e = names_add(names, name, &details);
    return e;
}

/* ---- For the part ---- */

static const char *const state_names[] = {
    [FINDING] = "finding", [CONNECTING] = "connecting", [OPEN] = "open", [ENDED] = "ended",
    [FAILED] = "failed", NULL,
};

static const Value connection_values[] = {
    { "name", VALUE_TEXT, .offset = offsetof(Connection, name) },
    { "state", VALUE_NAMED, .offset = offsetof(Connection, state), .names = state_names },
    { "from", VALUE_TEXT, .offset = offsetof(Connection, from) },
    { "to", VALUE_TEXT, .offset = offsetof(Connection, to) },
    { "program", VALUE_INT, .offset = offsetof(Connection, program) },
    { "sent", VALUE_UNSIGNED64, .offset = offsetof(Connection, sent) },
    { "received", VALUE_UNSIGNED64, .offset = offsetof(Connection, received) },
    { 0 },
};

const Value net_values[] = {
    { "connections", VALUE_LIST, .where = &connections, .next = offsetof(Connection, next),
      .item = connection_values, .help = "those of /net/tcp/connections; sent and received in bytes" },
    { "connections_open", VALUE_UNSIGNED, .where = &connections_open, .help = "at most 32" },
    { "searches", VALUE_UNSIGNED, .where = &searches_count, .help = "names being looked up" },
    { 0 },
};

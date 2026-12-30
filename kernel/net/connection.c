#include "net/connection.h"

#include <string.h>

#include "log.h"
#include "net/address.h"
#include "net/internal.h"
#include "net/search.h"
#include "process.h"
#include "resolver.h"

#define ADDRESSES 8  /* of one name, that are tried */
#define INTERFACES 4 /* that a driver may have */

typedef struct {
    Entry entry;   /* first */
    bool has_byte; /* one that was received only to learn whether there was something. With `calling` */
    uint8_t byte;

    /* net_lock covers the rest. entry.owner is another one for each address. */
    Error result; /* CONNECTING: of the address being tried. ERROR_NOTHING_NOW: not yet */
    bool room;    /* a write may work */
    bool unread;  /* a visitor that the server's stream hasn't given yet */
    bool keepalive, no_delay, sending; /* changed with `calling` too */
    NetworkAddress addresses[ADDRESSES];
    unsigned address_count, next_address;
    uint16_t port;
} Connection;

static Connection *connection_of(Resource *resource)
{
    return (Connection *)entry_of(resource);
}

/* ---- Events ---- */

void connection_connected(const void *owner)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e && e->state == CONNECTING) {
        ((Connection *)e)->result = OK;
        entry_give_work(e);
    }
    unlock(&net_lock);
}

void connection_has_data(const void *owner)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e)
        resolver_ready(&e->data.resource);
    unlock(&net_lock);
}

void connection_has_room(const void *owner)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e) {
        ((Connection *)e)->room = true;
        resolver_ready(&e->data.resource);
    }
    unlock(&net_lock);
}

void connection_failed(const void *owner, Error error)
{
    lock(&net_lock);
    Entry *e = entry_find_owner(owner);
    if (e && e->state == CONNECTING) {
        ((Connection *)e)->result = error;
        entry_give_work(e);
    } else if (e && e->state == OPEN) {
        entry_fail(e, error);
    }
    unlock(&net_lock);
}

/* ---- Connecting: the thread, with `calling` ---- */

/* The addresses are known. With net_lock. */
static void start_connecting(Connection *c)
{
    c->entry.state = CONNECTING;
    c->result = ERROR_NETWORK_NOT_FOUND; /* of none yet: the thread tries the first */
    entry_give_work(&c->entry);
}

static void addresses_found(void *owner, Error e, const NetworkAddress *list, unsigned count)
{
    Connection *c = owner;

    if (c->entry.state != FINDING)
        return;
    if (e != OK) {
        entry_fail(&c->entry, e);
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
    if (c->entry.state != CONNECTING)
        return false;
    if (c->next_address == c->address_count) {
        entry_fail(&c->entry, c->result);
        return false;
    }
    *to = c->addresses[c->next_address++];
    address_to_text(to, c->entry.address);
    c->entry.owner = net_new_owner();
    c->result = ERROR_NOTHING_NOW;
    return true;
}

static void try_next_address(Connection *c)
{
    NetworkConnection *driver = NULL;
    NetworkAddress to;
    Device *d;
    Error e;

    entry_close_driver(&c->entry);
    do {
        lock(&net_lock);
        bool taken = take_address(c, &to);
        void *owner = c->entry.owner;
        e = taken ? net_begin_locked(&d) : OK;
        if (taken && e != OK)
            entry_fail(&c->entry, ERROR_NETWORK_CONNECTION_LOST);
        unlock(&net_lock);
        if (!taken || e != OK)
            return;

        e = network_connect(d, &to, owner, &driver);
        lock(&net_lock);
        if (c->entry.owner != owner) /* the driver went away meanwhile */
            e = OK;
        else if (e == OK)
            c->entry.driver = driver; /* its events may have come already */
        else
            c->result = e;
        unlock(&net_lock);
        net_end(d);
    } while (e != OK);
}

static void check_option(const Connection *c, const char *key, Error e)
{
    if (e != OK)
        log_error("net", "%s: %s: %s", c->entry.name, key, error_text(e));
}

/* What was asked for before it opened. A failure here is no reason to lose the connection. */
static void set_options(const Connection *c, NetworkConnection *driver, Device *d)
{
    if (c->keepalive)
        check_option(c, "keepalive", network_set_option(d, driver, NETWORK_KEEPALIVE, 1));
    if (c->no_delay)
        check_option(c, "no_delay", network_set_option(d, driver, NETWORK_NO_DELAY, 1));
    if (!c->sending)
        check_option(c, "sending", network_end_sending(d, driver));
}

static void finish_connecting(Connection *c)
{
    NetworkAddress from;
    Device *d;

    lock(&net_lock);
    NetworkConnection *driver = entry_begin_call(&c->entry, &d);
    unlock(&net_lock);
    if (!driver)
        return; /* it is stopping, and will soon tell so */
    set_options(c, driver, d);
    Error e = network_local_address(d, driver, &from);
    net_end(d);
    lock(&net_lock);
    if (c->entry.state == CONNECTING && c->result == OK) { /* still */
        if (e == OK)
            address_to_text(&from, c->entry.from);
        c->entry.state = OPEN;
        c->room = true;
        entry_changed(&c->entry);
    }
    unlock(&net_lock);
}

static void run_connection(Entry *e)
{
    Connection *c = (Connection *)e;

    lock(&net_lock);
    EntryState state = e->state;
    Error result = c->result;
    unlock(&net_lock);
    if (state == CONNECTING && result == OK) {
        finish_connecting(c);
    } else if (state == CONNECTING && result != ERROR_NOTHING_NOW) {
        try_next_address(c);
    } else if (state == FAILED) { /* its time was over */
        search_cancel(c);
        entry_close_driver(e);
    }
}

/* ---- `data` ---- */

static Error data_opened(Resource *resource)
{
    Connection *c = connection_of(resource);

    lock(&net_lock);
    Error e = entry_check(&c->entry);
    unlock(&net_lock);
    return e;
}

static Error begin_data_call(Connection *c, NetworkConnection **driver, Device **d)
{
    lock(&net_lock);
    Error e = entry_check(&c->entry);
    if (e == OK) {
        *driver = entry_begin_call(&c->entry, d);
        if (!*driver) { /* it is stopping, and will soon tell so */
            e = ERROR_NETWORK_CONNECTION_LOST;
            entry_fail(&c->entry, e);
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
    if (e == ERROR_NETWORK_CONNECTION_LOST && c->entry.state == OPEN)
        entry_fail(&c->entry, e);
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
    e = end_data_call(c, d, e, *got, &c->entry.received);
    return e == OK && *got == 0 ? ERROR_STREAM_END : e;
}

/* Is there something to read? The driver can only tell by giving it. With `calling`. */
static Error look_for_byte(Connection *c)
{
    if (c->has_byte)
        return data_opened(&c->entry.data.resource);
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
    lock(&c->entry.calling);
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
    unlock(&c->entry.calling);
    return e;
}

/* Why nothing can be written, or OK. With net_lock. */
static Error check_sending(const Connection *c)
{
    Error e = entry_check(&c->entry);

    return (e == OK || e == ERROR_NOTHING_NOW) && !c->sending ? ERROR_BAD_REQUEST : e;
}

/* With `calling`. */
static Error send(Connection *c, const void *from, size_t size, size_t *written)
{
    NetworkConnection *driver;
    Device *d;
    Error e;

    lock(&net_lock);
    e = check_sending(c);
    unlock(&net_lock);
    if (e == OK)
        e = begin_data_call(c, &driver, &d);
    if (e != OK)
        return e;
    lock(&net_lock);
    c->room = false; /* before the call, since the event that says there is room may come before its end */
    unlock(&net_lock);
    e = network_send(d, driver, from, size, written);
    e = end_data_call(c, d, e, *written, &c->entry.sent);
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
        lock(&c->entry.calling);
        e = send(c, from, size, written);
        unlock(&c->entry.calling);
        return e;
    }
    lock(&net_lock);
    e = check_sending(c);
    if (e == OK && !from && !c->room)
        e = ERROR_NOTHING_NOW;
    unlock(&net_lock);
    return e;
}

/* ---- `settings` ---- */

static Error give_bool(DbValue *value, bool boolean)
{
    value->type = DB_BOOL;
    value->boolean = boolean;
    return OK;
}

/* The option of this key, or NULL. */
static bool *option_of(Connection *c, const char *key)
{
    if (strcmp(key, "keepalive") == 0)
        return &c->keepalive;
    return strcmp(key, "no_delay") == 0 ? &c->no_delay : NULL;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    Connection *c = connection_of(resource);
    const bool *option = option_of(c, key);

    lock(&net_lock);
    Error e = option                         ? give_bool(value, *option)
              : strcmp(key, "sending") == 0 ? give_bool(value, c->sending && c->entry.state != ENDED)
                                             : entry_get(&c->entry, key, value);
    unlock(&net_lock);
    return e;
}

static Error check_changes(Connection *c, const DbChange *changes)
{
    bool sending = c->sending;

    for (const DbChange *change = changes; change->action; change++) {
        bool is_sending = strcmp(change->key, "sending") == 0;

        if (change->action != DB_SET || (!is_sending && !option_of(c, change->key)))
            return ERROR_NOT_SUPPORTED;
        if (change->value.type != DB_BOOL || (is_sending && change->value.boolean && !sending))
            return ERROR_BAD_REQUEST;
        if (is_sending)
            sending = change->value.boolean;
    }
    return OK;
}

/* Tells the driver. driver: NULL if it isn't open, and then it is only remembered. */
static Error make_change(Connection *c, NetworkConnection *driver, Device *d, const DbChange *change)
{
    bool *setting = option_of(c, change->key), to = change->value.boolean;
    Error e = OK;

    if (!setting)
        setting = &c->sending;
    if (*setting == to)
        return OK;
    if (driver && setting == &c->sending)
        e = network_end_sending(d, driver);
    else if (driver)
        e = network_set_option(d, driver, setting == &c->keepalive ? NETWORK_KEEPALIVE : NETWORK_NO_DELAY, to);
    if (e != OK)
        return e;
    lock(&net_lock);
    *setting = to;
    unlock(&net_lock);
    return OK;
}

static Error update_settings(Resource *resource, const DbChange *changes)
{
    Connection *c = connection_of(resource);
    NetworkConnection *driver = NULL;
    Device *d;

    lock(&c->entry.calling);
    lock(&net_lock);
    Error e = c->entry.state == ENDED ? ERROR_GONE : check_changes(c, changes);
    if (e == OK && c->entry.state == OPEN)
        driver = entry_begin_call(&c->entry, &d);
    unlock(&net_lock);
    for (; e == OK && changes->action; changes++)
        e = make_change(c, driver, d, changes);
    if (driver)
        net_end(d);
    unlock(&c->entry.calling);
    resolver_ready(&c->entry.data.resource); /* who waits to write may have to give up */
    return e;
}

/* ---- Making ---- */

/* It isn't in the list any more, so nothing new is searched. */
static void connection_ended(Entry *e)
{
    search_cancel(e);
}

/* Not in the list yet. */
static Connection *create(const char *name, const char *to)
{
    static const char keys[] = "state\0error\0from\0to\0address\0program\0keepalive\0no_delay\0sending\0";
    Connection *c = mem_alloc(sizeof *c);

    if (!c)
        return NULL;
    memset(c, 0, sizeof *c);
    if (!entry_init(&c->entry, name, to)) {
        entry_free(&c->entry);
        return NULL;
    }
    c->entry.data.resource.read = read_data;
    c->entry.data.resource.write = write_data;
    c->entry.settings.resource.get = get_setting;
    c->entry.settings.resource.update = update_settings;
    c->entry.keys = keys;
    c->entry.run = run_connection;
    c->entry.ended = connection_ended;
    c->entry.program = process_current();
    c->sending = true;
    return c;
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

/* Puts it in the list. opened: its `data` is open from now on; without it, it has 30 s. */
static Error put_in_list(Connection *c, bool opened)
{
    lock(&net_lock);
    Error e = entries_have_room() ? entry_add(&c->entry) : ERROR_NO_MEMORY;
    if (e == OK) {
        entry_hold(&c->entry); /* the caller's */
        entry_show(&c->entry);
        if (opened)
            entry_use_data(&c->entry);
        else
            entry_set_limit(&c->entry);
    }
    unlock(&net_lock);
    if (e != OK)
        entry_free(&c->entry);
    return e;
}

/* The caller is one of its users. With `calling`, so that a search can't begin after the end has cancelled it. */
static Error begin_connecting(Connection *c, const Destination *to)
{
    Error e = OK;

    lock(&c->entry.calling);
    lock(&net_lock);
    bool begins = c->entry.state == FINDING; /* or it was removed already */
    c->port = to->address.port;
    if (begins && !to->host[0]) {
        c->addresses[0] = to->address;
        c->address_count = 1;
        start_connecting(c);
    }
    unlock(&net_lock);
    if (begins && to->host[0])
        e = search_start(to->host, c, addresses_found);
    unlock(&c->entry.calling);
    return e;
}

Error connection_open_new(const char *text, Resource **data)
{
    Destination to;

    if (!destination_from_text(text, &to))
        return ERROR_FILE_BAD_NAME;
    Error e = check_network(&to);
    if (e != OK)
        return e;
    Connection *c = create(NULL, text);
    if (!c)
        return ERROR_NO_MEMORY;
    c->entry.data.resource.opened = data_opened;
    e = put_in_list(c, true);
    if (e != OK)
        return e;
    e = begin_connecting(c, &to);
    if (e == OK)
        *data = &c->entry.data.resource;
    else
        entry_close_data(&c->entry.data.resource);
    entry_release(&c->entry);
    return e;
}

Error connection_create(const char *name, const char *text)
{
    Destination to;

    if (!destination_from_text(text, &to))
        return ERROR_BAD_REQUEST;
    Error network = check_network(&to);
    Connection *c = create(name, text);
    if (!c)
        return ERROR_NO_MEMORY;
    Error e = put_in_list(c, false);
    if (e != OK)
        return e;
    e = network == OK ? begin_connecting(c, &to) : network;
    if (e != OK) {
        lock(&net_lock);
        if (c->entry.state == FINDING)
            entry_fail(&c->entry, e);
        unlock(&net_lock);
    }
    entry_release(&c->entry);
    return OK;
}

/* ---- Visitors ---- */

Entry *connection_new_visitor(Entry *server)
{
    Connection *c = create(NULL, NULL);

    if (!c)
        return NULL;
    c->entry.server = server;
    c->entry.program = 0;
    c->entry.state = OPEN;
    c->room = c->unread = true;
    return &c->entry;
}

bool connection_is_unread(const Entry *visitor)
{
    return ((const Connection *)visitor)->unread;
}

void connection_set_read(Entry *visitor)
{
    ((Connection *)visitor)->unread = false;
}

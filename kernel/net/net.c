/* /net: its folders, the driver, and the thread that does what the driver's events ask for.
 * Full description: doc/internals/net.md */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "devices/network.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "net/begin.h"
#include "net/changes.h"
#include "net/connection.h"
#include "net/entry.h"
#include "net/internal.h"
#include "net/names.h"
#include "net/ping.h"
#include "net/search.h"
#include "net/server.h"
#include "net/udp.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/db-key.h"

#define INTERFACES 4 /* that a driver may have */

Lock net_lock; /* covers these too */
static Device *device; /* the driver's, or NULL */
static uintptr_t last_owner;
static _Atomic(Thread *) thread; /* NULL until the first connection, name or ping */

/* From the first open of a folder on. */
typedef enum {
    FOLDER_NET,
    FOLDER_TCP, /* these three have those of UDP after them, in the same order */
    FOLDER_CONNECTIONS,
    FOLDER_SERVER,
    FOLDER_UDP,
    FOLDER_UDP_CONNECTIONS,
    FOLDER_UDP_SERVER,
    FOLDER_NAMES,
    FOLDER_PING,
    FOLDERS
} FolderNumber;
static Resource *folders;

static uint64_t (*test_time)(void); /* of a test, or NULL */

/* TCP's folder, or the one of UDP in its place. */
static FolderNumber folder_of(Protocol protocol, FolderNumber tcp)
{
    return protocol == NET_UDP ? tcp + (FOLDER_UDP - FOLDER_TCP) : tcp;
}

/* ---- For the other files ---- */

Error net_begin_locked(Device **d)
{
    *d = device;
    return device ? device_begin(device) : ERROR_GONE;
}

Error net_begin(Device **d)
{
    lock(&net_lock);
    Error e = net_begin_locked(d);
    unlock(&net_lock);
    return e;
}

void net_end(Device *d)
{
    device_end(d);
}

Error net_check(const Destination *to)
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

void *net_new_owner(void)
{
    if (++last_owner == 0) /* NULL is nobody */
        last_owner++;
    return (void *)last_owner;
}

void net_wake(void)
{
    Thread *t = atomic_load(&thread);

    if (t)
        thread_wake(t);
}

uint64_t net_now_us(void)
{
    return test_time ? test_time() : time_now_us();
}

void net_set_time(uint64_t (*now_us)(void))
{
    test_time = now_us;
}

void net_connections_changed(Protocol protocol, const char *name)
{
    if (!folders)
        return;
    char *key = db_key_inside("", name);
    resolver_changed(&folders[folder_of(protocol, FOLDER_CONNECTIONS)], key ? key : ""); /* without memory: anything */
    mem_free(key);
}

void net_servers_changed(Protocol protocol, uint16_t port)
{
    char key[8];

    snprintf(key, sizeof key, "%u", port);
    if (folders)
        resolver_changed(&folders[folder_of(protocol, FOLDER_SERVER)], key);
}

/* ---- The driver ---- */

static void added_event(Device *d)
{
    lock(&net_lock);
    bool first = !device;
    if (first)
        device = d;
    unlock(&net_lock);
    if (!first)
        log_error("net", "%s isn't used: there is another network", d->name);
}

static void removed_event(Device *d, bool restarting)
{
    (void)restarting;
    lock(&net_lock);
    if (device == d) {
        device = NULL;
        entries_lost();
        searches_lost();
        pings_lost();
    }
    unlock(&net_lock);
}

static void address_found_event(Device *d, void *owner, Error e, const NetworkAddress *list,
                                unsigned count)
{
    (void)d;
    search_found(owner, e, list, count);
}

static void connected_event(Device *d, void *owner)
{
    (void)d;
    connection_connected(owner);
}

static void data_event(Device *d, void *owner)
{
    (void)d;
    entry_has_data(owner);
}

static void room_event(Device *d, void *owner)
{
    (void)d;
    entry_has_room(owner);
}

static void failed_event(Device *d, void *owner, Error e)
{
    (void)d;
    connection_failed(owner, e);
}

static void visitor_event(Device *d, void *owner)
{
    (void)d;
    server_has_visitor(owner);
}

static void name_found_event(Device *d, void *owner, Error e, const char *name)
{
    (void)d;
    search_found_name(owner, e, name);
}

static void ping_event(Device *d, void *owner, Error e, uint32_t microseconds)
{
    (void)d;
    ping_answered(owner, e, microseconds);
}

/* Not used yet. */
static void interfaces_changed_event(Device *d)
{
    (void)d;
}

static NetworkEvents events = {
    .common = { "network", added_event, removed_event },
    .address_found_event = address_found_event,
    .name_found_event = name_found_event,
    .ping_event = ping_event,
    .connected_event = connected_event,
    .visitor_event = visitor_event,
    .data_event = data_event,
    .room_event = room_event,
    .failed_event = failed_event,
    .interfaces_changed_event = interfaces_changed_event,
};

/* ---- The thread ---- */

static void run_net(void *arg)
{
    (void)arg;
    for (;;) {
        searches_run();
        uint32_t entries_ms = entries_run(), names_ms = names_run();
        thread_sleep(entries_ms < names_ms ? entries_ms : names_ms); /* a wake that came meanwhile counts */
    }
}

/* At the first connection, name or ping, so that a computer without a network pays nothing for it. The opens take
 * turns. */
static Error start_thread(void)
{
    if (!atomic_load(&thread))
        atomic_store(&thread, thread_create("net", run_net, NULL, NET_STACK_SIZE, PRIORITY_NORMAL));
    return atomic_load(&thread) ? OK : ERROR_NO_MEMORY;
}

/* ---- The folders ---- */

static Error list_net(Names *names, const Details *details)
{
    Error e = names_add(names, "names", details);

    if (e == OK)
        e = names_add(names, "ping", details);
    if (e == OK)
        e = names_add(names, "tcp", details);
    return e == OK ? names_add(names, "udp", details) : e;
}

static Error list_protocol(Names *names, const Details *details)
{
    Error e = names_add(names, "connections", details);

    return e == OK ? names_add(names, "server", details) : e;
}

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    static const Details details = { .type = RESOURCE_FOLDER };

    if (*inside)
        return ERROR_NOT_FOUND;
    switch ((FolderNumber)(resource - folders)) {
    case FOLDER_NET: return list_net(names, &details);
    case FOLDER_TCP:
    case FOLDER_UDP: return list_protocol(names, &details);
    case FOLDER_CONNECTIONS: return entries_list(NET_TCP, names);
    case FOLDER_UDP_CONNECTIONS: return entries_list(NET_UDP, names);
    case FOLDER_SERVER: return entries_list_ports(NET_TCP, names);
    case FOLDER_UDP_SERVER: return entries_list_ports(NET_UDP, names);
    default: return OK; /* any name can be opened there, so there is no list */
    }
}

static Error update_tcp(Resource *folder, const DbChange *changes)
{
    (void)folder;
    return changes_make(NET_TCP, changes);
}

static Error update_udp(Resource *folder, const DbChange *changes)
{
    (void)folder;
    return changes_make(NET_UDP, changes);
}

static Error give_folder(FolderNumber number, Resource **resource)
{
    if (!folders) {
        Resource *new = mem_alloc(FOLDERS * sizeof *new);

        if (!new)
            return ERROR_NO_MEMORY;
        for (int i = 0; i < FOLDERS; i++)
            new[i] = (Resource){ .type = RESOURCE_FOLDER, .list = list_folder };
        new[FOLDER_CONNECTIONS].update = update_tcp;
        new[FOLDER_UDP_CONNECTIONS].update = update_udp;
        lock(&net_lock);
        folders = new;
        unlock(&net_lock);
    }
    *resource = &folders[number];
    return OK;
}

/* What comes after this folder in the path, "" for itself; or NULL: the path isn't there. */
static const char *rest_in(const char *folder, const char *path)
{
    size_t length = strlen(folder);

    if (strncmp(path, folder, length) != 0 || (path[length] && path[length] != '/'))
        return NULL;
    return path[length] ? path + length + 1 : path + length;
}

/* What is made there needs the thread, and only opens may start it. */
static Error open_connections(Protocol protocol, const char *inside, unsigned how, Resource **resource)
{
    Error e = how & OPEN_WRITE ? start_thread() : OK;

    if (e != OK)
        return e;
    return *inside ? entry_open_inside(protocol, inside, resource)
                   : give_folder(folder_of(protocol, FOLDER_CONNECTIONS), resource);
}

static Error open_server(Protocol protocol, const char *inside, Resource **resource)
{
    uint16_t port;

    if (!*inside)
        return give_folder(folder_of(protocol, FOLDER_SERVER), resource);
    if (strchr(inside, '/'))
        return protocol == NET_UDP ? udp_open_answer(inside, resource) : ERROR_FILE_NOT_FOUND;
    if (!port_from_text(inside, &port))
        return ERROR_FILE_BAD_NAME;
    Error e = start_thread();
    return e == OK ? begin_server(protocol, NULL, port, resource) : e;
}

/* What is in /net/tcp or /net/udp. */
static Error open_protocol(Protocol protocol, const char *inside, unsigned how, Resource **resource)
{
    const char *rest;

    if (!*inside)
        return give_folder(folder_of(protocol, FOLDER_TCP), resource);
    if ((rest = rest_in("connections", inside)))
        return open_connections(protocol, rest, how, resource);
    if ((rest = rest_in("server", inside)))
        return open_server(protocol, rest, resource);
    if (strchr(inside, '/'))
        return ERROR_FILE_NOT_FOUND;
    Error e = start_thread();
    return e == OK ? begin_connection(protocol, inside, resource) : e;
}

/* A folder in which any name or address, `inside`, can be opened. */
static Error open_host(FolderNumber folder, const char *inside, Resource **resource)
{
    if (!*inside)
        return give_folder(folder, resource);
    if (strchr(inside, '/'))
        return ERROR_FILE_NOT_FOUND;
    Error e = start_thread();
    if (e != OK)
        return e;
    return folder == FOLDER_NAMES ? names_open(inside, resource) : ping_open(inside, resource);
}

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const char *rest;

    (void)instance;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (!*inside)
        return give_folder(FOLDER_NET, resource);
    if ((rest = rest_in("tcp", inside)))
        return open_protocol(NET_TCP, rest, how, resource);
    if ((rest = rest_in("udp", inside)))
        return open_protocol(NET_UDP, rest, how, resource);
    if ((rest = rest_in("names", inside)))
        return open_host(FOLDER_NAMES, rest, resource);
    if ((rest = rest_in("ping", inside)))
        return open_host(FOLDER_PING, rest, resource);
    return ERROR_FILE_NOT_FOUND;
}

/* ---- The part ---- */

static Part part = { .name = "net", .lock = &net_lock, .values = net_values };

void net_init(void)
{
    lock_init(&net_lock);
    searches_init();
    part_register(&part);
    events_register(&events.common);
    if (!resolver_add("net", open_inside, NULL))
        kernel_crash("no memory for /net");
}

MODULE(net_init);

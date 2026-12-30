/* /net: its folders, the driver, and the thread that does what the driver's events ask for.
 * Full description: doc/internals/net.md */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "devices/network.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "net/changes.h"
#include "net/connection.h"
#include "net/internal.h"
#include "net/search.h"
#include "net/server.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"
#include "resolver/db-key.h"

Lock net_lock; /* covers these too */
static Device *device; /* the driver's, or NULL */
static uintptr_t last_owner;
static _Atomic(Thread *) thread; /* NULL until the first connection */

/* From the first open of a folder on. */
typedef enum { FOLDER_NET, FOLDER_TCP, FOLDER_CONNECTIONS, FOLDER_SERVER, FOLDERS } FolderNumber;
static Resource *folders;

static uint64_t (*test_time)(void); /* of a test, or NULL */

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

void net_connections_changed(const char *name)
{
    if (!folders)
        return;
    char *key = db_key_inside("", name);
    resolver_changed(&folders[FOLDER_CONNECTIONS], key ? key : ""); /* without memory: anything */
    mem_free(key);
}

void net_servers_changed(uint16_t port)
{
    char key[8];

    snprintf(key, sizeof key, "%u", port);
    if (folders)
        resolver_changed(&folders[FOLDER_SERVER], key);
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
    connection_has_data(owner);
}

static void room_event(Device *d, void *owner)
{
    (void)d;
    connection_has_room(owner);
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

/* What the next ones are about isn't used yet, so they never come, or don't matter. */

static void name_found_event(Device *d, void *owner, Error e, const char *name)
{
    (void)d, (void)owner, (void)e, (void)name;
}

static void ping_event(Device *d, void *owner, Error e, uint32_t microseconds)
{
    (void)d, (void)owner, (void)e, (void)microseconds;
}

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
        thread_sleep(entries_run()); /* a wake that came meanwhile counts */
    }
}

/* At the first connection, so that a computer without a network pays nothing for it. The opens take turns. */
static Error start_thread(void)
{
    if (!atomic_load(&thread))
        atomic_store(&thread, thread_create("net", run_net, NULL, NET_STACK_SIZE, PRIORITY_NORMAL));
    return atomic_load(&thread) ? OK : ERROR_NO_MEMORY;
}

/* ---- The folders ---- */

static Error list_folder(Resource *resource, const char *inside, Names *names)
{
    static const Details details = { .type = RESOURCE_FOLDER };
    Error e;

    if (*inside)
        return ERROR_NOT_FOUND;
    switch ((FolderNumber)(resource - folders)) {
    case FOLDER_NET: return names_add(names, "tcp", &details);
    case FOLDER_TCP:
        e = names_add(names, "connections", &details);
        return e == OK ? names_add(names, "server", &details) : e;
    case FOLDER_SERVER: return entries_list_ports(names);
    default: return entries_list(names);
    }
}

static Error give_folder(FolderNumber number, Resource **resource)
{
    if (!folders) {
        Resource *new = mem_alloc(FOLDERS * sizeof *new);

        if (!new)
            return ERROR_NO_MEMORY;
        for (int i = 0; i < FOLDERS; i++)
            new[i] = (Resource){ .type = RESOURCE_FOLDER, .list = list_folder };
        new[FOLDER_CONNECTIONS].update = changes_make;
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
static Error open_connections(const char *inside, unsigned how, Resource **resource)
{
    Error e = how & OPEN_WRITE ? start_thread() : OK;

    if (e != OK)
        return e;
    return *inside ? entry_open_inside(inside, resource) : give_folder(FOLDER_CONNECTIONS, resource);
}

static Error open_server(const char *inside, Resource **resource)
{
    uint16_t port;

    if (!*inside)
        return give_folder(FOLDER_SERVER, resource);
    if (strchr(inside, '/'))
        return ERROR_FILE_NOT_FOUND;
    if (!port_from_text(inside, &port))
        return ERROR_FILE_BAD_NAME;
    Error e = start_thread();
    return e == OK ? server_open_new(port, resource) : e;
}

static Error open_tcp(const char *inside, unsigned how, Resource **resource)
{
    const char *rest;

    if (!*inside)
        return give_folder(FOLDER_TCP, resource);
    if ((rest = rest_in("connections", inside)))
        return open_connections(rest, how, resource);
    if ((rest = rest_in("server", inside)))
        return open_server(rest, resource);
    if (strchr(inside, '/'))
        return ERROR_FILE_NOT_FOUND;
    Error e = start_thread();
    return e == OK ? connection_open_new(inside, resource) : e;
}

static Error open_inside(void *instance, const char *inside, unsigned how, Resource **resource)
{
    const char *rest = rest_in("tcp", inside);

    (void)instance;
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    if (!*inside)
        return give_folder(FOLDER_NET, resource);
    return rest ? open_tcp(rest, how, resource) : ERROR_FILE_NOT_FOUND;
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

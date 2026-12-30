/* /net: its folders, the driver, and the thread that does what the driver's events ask for.
 * Full description: doc/internals/net.md */
#include <stdatomic.h>
#include <string.h>

#include "devices/network.h"
#include "kernel.h"
#include "log.h"
#include "module.h"
#include "net/connection.h"
#include "net/internal.h"
#include "net/search.h"
#include "part.h"
#include "platform_limits.h"
#include "resolver.h"

Lock net_lock; /* covers these too */
static Device *device; /* the driver's, or NULL */
static uintptr_t last_owner;
static _Atomic(Thread *) thread; /* NULL until the first connection */

/* From the first open of a folder on. */
typedef enum { FOLDER_NET, FOLDER_TCP, FOLDER_CONNECTIONS, FOLDERS } FolderNumber;
static Resource *folders;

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

void net_connections_changed(const char *key)
{
    if (folders)
        resolver_changed(&folders[FOLDER_CONNECTIONS], key);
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
        connections_lost();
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

/* What the next ones are about isn't used yet, so they never come, or don't matter. */

static void name_found_event(Device *d, void *owner, Error e, const char *name)
{
    (void)d, (void)owner, (void)e, (void)name;
}

static void ping_event(Device *d, void *owner, Error e, uint32_t microseconds)
{
    (void)d, (void)owner, (void)e, (void)microseconds;
}

static void visitor_event(Device *d, void *owner)
{
    (void)d, (void)owner;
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
        connections_run();
        thread_sleep(FOREVER); /* a wake that came meanwhile counts */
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

    if (*inside)
        return ERROR_NOT_FOUND;
    switch ((FolderNumber)(resource - folders)) {
    case FOLDER_NET: return names_add(names, "tcp", &details);
    case FOLDER_TCP: return names_add(names, "connections", &details);
    default: return connections_list(names);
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

static Error open_tcp(const char *inside, Resource **resource)
{
    const char *rest = rest_in("connections", inside);

    if (!*inside)
        return give_folder(FOLDER_TCP, resource);
    if (rest)
        return *rest ? connection_open_inside(rest, resource)
                     : give_folder(FOLDER_CONNECTIONS, resource);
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
    return rest ? open_tcp(rest, resource) : ERROR_FILE_NOT_FOUND;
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

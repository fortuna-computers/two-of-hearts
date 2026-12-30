/* The drivers' devices: announcing them to the modules, and the calls to them. */
#include <stdio.h>
#include <string.h>

#include "driver_internal.h"
#include "kernel.h"
#include "log.h"

#define SLOW_MS 10000

/* The types of devices, each from the first time that somebody wants to hear of it. They are never
 * removed, and type and count change in an order that lets type_events look without a lock. */
#define TYPES 16
typedef struct {
    const char *type;
    DeviceEvents *module, *borrower;
    _Atomic(DeviceEvents *) hears; /* the borrower if there is one, or else the module */
} Type;
static Type types[TYPES];
static atomic_int type_count;

/* ---- Who hears of the devices ---- */

static Type *find_type(const char *type)
{
    int count = atomic_load(&type_count);

    for (int i = 0; type && i < count; i++)
        if (strcmp(types[i].type, type) == 0)
            return &types[i];
    return NULL;
}

/* With parts_lock held. */
static Type *make_type(const char *type)
{
    Type *t = find_type(type);
    int count = atomic_load(&type_count);

    if (t)
        return t;
    if (count == TYPES)
        kernel_crash("drivers: %s: more than %d device types", type, TYPES);
    types[count].type = type;
    atomic_store(&type_count, count + 1);
    return &types[count];
}

DeviceEvents *type_events(const char *type)
{
    Type *t = find_type(type);

    return t ? atomic_load(&t->hears) : NULL;
}

void type_set_events(const char *type, DeviceEvents *events)
{
    atomic_store(&make_type(type)->hears, events);
}

static void check_type(const char *call, const DeviceEvents *events)
{
    if (!events->type || !events->type[0])
        kernel_crash("%s: no device type", call);
}

void events_register(DeviceEvents *events)
{
    check_type("events_register", events);
    lock(&parts_lock);
    Type *t = make_type(events->type);
    if (t->module)
        kernel_crash("events_register: device type %s already has a module", events->type);
    if (drivers_started()) /* it would miss the devices that are already there */
        kernel_crash("events_register called after drivers_start");
    t->module = events;
    if (!t->borrower)
        atomic_store(&t->hears, events);
    unlock(&parts_lock);
}

void devices_borrow(DeviceEvents *borrower)
{
    check_type("devices_borrow", borrower);
    check_other_thread("devices_borrow");
    lock(&parts_lock);
    Type *t = make_type(borrower->type);
    if (t->borrower)
        kernel_crash("devices_borrow: device type %s is already borrowed", borrower->type);
    t->borrower = borrower;
    unlock(&parts_lock);
    drivers_give(borrower->type, borrower);
}

void devices_return(DeviceEvents *borrower)
{
    check_type("devices_return", borrower);
    check_other_thread("devices_return");
    lock(&parts_lock);
    Type *t = make_type(borrower->type);
    if (t->borrower != borrower)
        kernel_crash("devices_return: device type %s isn't borrowed by this one", borrower->type);
    DeviceEvents *module = t->module;
    unlock(&parts_lock);
    drivers_give(borrower->type, module);

    lock(&parts_lock); /* only now, so that nobody borrows them halfway */
    t->borrower = NULL;
    unlock(&parts_lock);
}

/* ---- Telling them. The events run without parts_lock, in the driver's thread or in "drivers".
 * While one runs, `telling` is set, and whoever set it also tells of a removal that came
 * meanwhile. So no thread of a driver ever waits here for a module. ---- */

/* Frees it with the last user. With parts_lock held. */
static void release(Device *d)
{
    if (--d->users == 0)
        mem_free(d);
    else if (d->awaited)
        drivers_wake();
}

/* For a device that is already out of the list. */
static void finish_removal(Device *d, bool restarting)
{
    lock(&parts_lock);
    d->removed = true;
    bool telling = d->telling;
    DeviceEvents *events = d->told;
    unlock(&parts_lock);
    if (telling)
        return;

    log_info("drivers", "%s: removed %s", d->driver->part.name, d->name);
    if (events)
        events->removed_event(d, restarting);

    lock(&parts_lock);
    release(d);
    unlock(&parts_lock);
}

/* With telling and told set. The device may be gone when it returns. */
static void tell_added(Device *d)
{
    if (d->told)
        d->told->added_event(d);

    lock(&parts_lock);
    d->telling = false;
    if (d->awaited)
        drivers_wake();
    bool removed = d->removed;
    unlock(&parts_lock);
    if (removed)
        finish_removal(d, false);
}

Device *device_add(Driver *driver, const char *name, void *driver_data)
{
    Device *d = mem_alloc(sizeof *d);

    if (!d) {
        log_error("drivers", "%s: no memory to add %s", driver->part.name, name);
        return NULL;
    }
    *d = (Device){ .driver = driver, .driver_data = driver_data, .users = 1 };
    snprintf(d->name, sizeof d->name, "%s", name);

    lock(&parts_lock);
    bool running = driver->state.running;
    if (running) {
        d->gone = !driver->state.open; /* it is about to stop */
        d->next = driver->state.devices;
        driver->state.devices = d;
        d->told = device_events(d);
        d->telling = true;
    }
    unlock(&parts_lock);
    if (!running) {
        log_error("drivers", "%s: tried to add %s while stopped", driver->part.name, name);
        mem_free(d);
        return NULL;
    }

    log_info("drivers", "%s: added %s", driver->part.name, d->name);
    tell_added(d);
    return d;
}

void device_remove(Device *d)
{
    DriverState *state = &d->driver->state;

    lock(&parts_lock);
    /* A driver may do it in its stop(). In its start(), it is the device that went away. */
    bool restarting = d->driver->part.status.phase == PART_RESTARTING && !state->open;
    Device **link = &state->devices;
    while (*link && *link != d)
        link = &(*link)->next;
    if (!*link)
        kernel_crash("device_remove: not a device of driver %s", d->driver->part.name);
    *link = d->next;
    d->gone = true;
    unlock(&parts_lock);
    finish_removal(d, restarting);
}

void devices_remove_all(Driver *driver, bool restarting)
{
    for (;;) {
        lock(&parts_lock);
        Device *d = driver->state.devices;
        if (d) {
            driver->state.devices = d->next;
            d->gone = true;
        }
        unlock(&parts_lock);
        if (!d)
            return;
        finish_removal(d, restarting);
    }
}

/* Waits for a wake about d. With parts_lock held, except during the wait. */
static void wait_for_device(Device *d, bool *logged)
{
    d->awaited = true;
    unlock(&parts_lock);
    if (!thread_sleep(SLOW_MS) && !*logged) {
        log_error("drivers", "%s: still waiting for a call or event of %s to end",
                  d->driver->part.name, d->name);
        *logged = true;
    }
    lock(&parts_lock);
    d->awaited = false;
}

/* One that `events` wasn't told of, or NULL. With parts_lock held. */
static Device *next_to_give(Driver *driver, DeviceEvents *events)
{
    Device *d = driver->state.devices;

    while (d && d->told == events)
        d = d->next;
    return d;
}

void devices_give(Driver *driver, DeviceEvents *events)
{
    Device *d;

    lock(&parts_lock);
    while ((d = next_to_give(driver, events))) {
        bool logged = false;

        if (d->telling) { /* device_add, in another thread */
            d->users++;
            while (d->telling)
                wait_for_device(d, &logged);
            release(d);
            continue; /* it may have been removed */
        }

        d->telling = true;
        DeviceEvents *old = d->told;
        unlock(&parts_lock);
        if (old)
            old->removed_event(d, true);

        lock(&parts_lock);
        while (d->users > 1)
            wait_for_device(d, &logged);
        d->module_data = NULL;
        d->told = d->removed ? NULL : events;
        unlock(&parts_lock);
        tell_added(d);
        lock(&parts_lock);
    }
    unlock(&parts_lock);
}

Error device_begin(Device *d)
{
    lock(&parts_lock);
    bool accepts = !d->gone;
    if (accepts) {
        d->users++;
        d->driver->state.calls++;
    }
    unlock(&parts_lock);
    return accepts ? OK : ERROR_GONE;
}

void device_end(Device *d)
{
    lock(&parts_lock);
    driver_call_ended(d->driver);
    release(d);
    unlock(&parts_lock);
}

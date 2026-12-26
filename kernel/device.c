/* The drivers' devices: announcing them to the modules, and the calls to them. */
#include <stdio.h>

#include "driver_internal.h"
#include "kernel.h"
#include "log.h"

DeviceEvents *registered_events[DEVICE_TYPES];

void events_register(DeviceEvents *events)
{
    if (events->type <= DEVICE_NONE || events->type >= DEVICE_TYPES)
        kernel_crash("events_register: no device type %d", (int)events->type);
    if (registered_events[events->type])
        kernel_crash("events_register: device type %d already has a module", (int)events->type);
    if (drivers_started()) /* interrupts already read the table, which has no lock */
        kernel_crash("events_register called after drivers_start");
    registered_events[events->type] = events;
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
    }
    unlock(&parts_lock);
    if (!running) {
        log_error("drivers", "%s: tried to add %s while stopped", driver->part.name, name);
        mem_free(d);
        return NULL;
    }

    log_info("drivers", "%s: added %s", driver->part.name, d->name);
    DeviceEvents *events = device_events(d);
    if (events)
        events->added_event(d);
    return d;
}

/* Frees it with the last user. With parts_lock held. */
static void release(Device *d)
{
    if (--d->users == 0)
        mem_free(d);
}

/* For a device that is already out of the list. */
static void finish_removal(Device *d, bool restarting)
{
    log_info("drivers", "%s: removed %s", d->driver->part.name, d->name);
    DeviceEvents *events = device_events(d);
    if (events)
        events->removed_event(d, restarting);

    lock(&parts_lock);
    release(d);
    unlock(&parts_lock);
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

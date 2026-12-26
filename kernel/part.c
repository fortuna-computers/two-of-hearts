/* The list of parts, with their statuses and counts. */
#include <string.h>

#include "kernel.h"
#include "part_internal.h"

Lock parts_lock;

static Part *parts; /* in the order they were added */
static bool closed;

void parts_init(void)
{
    lock_init(&parts_lock);
}

static void add_locked(Part *part)
{
    if (!part->name || !part->name[0])
        kernel_crash("a part has no name");
    if (closed)
        kernel_crash("part %s registered after drivers_start", part->name);

    Part **last = &parts;
    for (; *last; last = &(*last)->next)
        if (strcmp((*last)->name, part->name) == 0)
            kernel_crash("two parts have the name %s", part->name);
    part_check_values(part);
    part_check_actions(part);
    *last = part;
}

void part_add_driver_locked(Part *part)
{
    part->is_driver = true;
    add_locked(part);
}

void parts_close_locked(void)
{
    closed = true;
}

void part_register(Part *part)
{
    lock(&parts_lock);
    add_locked(part);
    part->status.phase = PART_WORKING;
    unlock(&parts_lock);
}

void part_set_failed(Part *part, Error e)
{
    lock(&parts_lock);
    if (part->is_driver)
        kernel_crash("part_set_failed: %s is a driver", part->name);
    part->status = (PartStatus){ .phase = e == OK ? PART_WORKING : PART_FAILED, .error = e };
    unlock(&parts_lock);
}

void part_count_error_locked(Part *part, Error e)
{
    part->counts.errors++;
    part->counts.last_error = e;
    part->counts.last_error_us = time_now_us();
}

void part_count_error(Part *part, Error e)
{
    lock(&parts_lock);
    part_count_error_locked(part, e);
    unlock(&parts_lock);
}

Part *part_next(Part *previous)
{
    Part *next = previous ? previous->next : parts;

    if (part_after_crash() && !mem_accessible(next, sizeof *next, false))
        return NULL;
    return next;
}

Part *part_find(const char *name)
{
    Part *part = parts;

    while (part && strcmp(part->name, name) != 0)
        part = part->next;
    return part;
}

void part_status(Part *part, PartStatus *status)
{
    bool locked = part_lock(&parts_lock);
    *status = part->status;
    part_unlock(&parts_lock, locked);
}

void part_counts(Part *part, PartCounts *counts)
{
    bool locked = part_lock(&parts_lock);
    *counts = part->counts;
    part_unlock(&parts_lock, locked);
}

#include "locks.h"

#include <string.h>

#include "look.h"
#include "process_internal.h"
#include "resolver/places.h"
#include "resolver/waits.h"

#define SPARES 4

/* It exists while somebody has the lock or waits for it. */
typedef struct HeldLock HeldLock;
struct HeldLock {
    OpenResource *open;     /* NULL: a spare that isn't used */
    bool turn;              /* taken; see waits.h, which keeps the order of those that wait */
    const Process *process; /* the holder */
    const Thread *thread;   /* the same; NULL: nobody, or one that is still counted in `waiting` */
    char path[LOOK_PATH_SIZE]; /* how the holder opened it */
    unsigned waiting;
    HeldLock *next;
};

/* Covers the list, the spares and all in them, and each places_holder_died. But `turn` is covered by the lock of
 * waits.c while somebody is counted in `waiting`: nobody else looks at it there. */
static Lock list_lock;
static HeldLock *first;
static HeldLock spares[SPARES]; /* used first: mem_alloc with mem_free takes 4.5 us on the Nano */

void locks_init(void)
{
    lock_init(&list_lock);
}

/* ---- The list. With the lock ---- */

static HeldLock *find(const OpenResource *open)
{
    HeldLock *l = first;

    while (l && l->open != open)
        l = l->next;
    return l;
}

static HeldLock *new_or_spare(void)
{
    for (int i = 0; i < SPARES; i++)
        if (!spares[i].open)
            return &spares[i];
    return mem_alloc(sizeof(HeldLock));
}

static HeldLock *find_or_add(OpenResource *open)
{
    HeldLock *l = find(open);

    if (l)
        return l;
    l = new_or_spare();
    if (l) {
        *l = (HeldLock){ .open = open, .next = first };
        first = l;
    }
    return l;
}

static void remove_if_unused(HeldLock *l)
{
    HeldLock **link = &first;

    if (l->thread || l->waiting > 0)
        return;
    while (*link != l)
        link = &(*link)->next;
    *link = l->next;
    if (l >= spares && l < spares + SPARES)
        l->open = NULL;
    else
        mem_free(l);
}

static void give_back(HeldLock *l, bool died)
{
    if (died)
        *places_holder_died(l->open) = true;
    l->thread = NULL;
    if (l->waiting > 0)
        turn_end(&l->turn);
    remove_if_unused(l);
}

/* ---- Taking it ---- */

static Error wait_turn(HeldLock *l, uint32_t limit_ms)
{
    WaitItem item = { 0 }; /* no resource: only the end of the turn wakes it */
    Waiter waiter;
    Error e = OK;

    waits_begin(&waiter, &item, 1, limit_ms);
    while (!turn_take(&l->turn, &waiter, 0) && (e = waits_sleep(&waiter)) == OK)
        ;
    waits_end(&waiter);
    return e;
}

/* With the lock. It has the turn. */
static void become_holder(HeldLock *l, const Process *process, const char *path, bool *last_holder_died)
{
    bool *died = places_holder_died(l->open);

    l->process = process;
    l->thread = thread_self();
    look_path(l->path, path);
    *last_holder_died = *died;
    *died = false;
}

/* After those that came before. It is counted in `waiting`. */
static Error take_in_turn(HeldLock *l, const Process *process, const char *path, uint32_t limit_ms,
                          bool *last_holder_died)
{
    Error e = wait_turn(l, limit_ms);

    lock(&list_lock);
    l->waiting--;
    if (e == OK)
        become_holder(l, process, path, last_holder_died);
    remove_if_unused(l);
    unlock(&list_lock);
    return e;
}

Error resource_lock(const Process *process, OpenResource *open, const char *path, uint32_t limit_ms,
                    bool *last_holder_died)
{
    bool must_wait = false;
    Error e = OK;

    *last_holder_died = false;
    lock(&list_lock);
    HeldLock *l = find_or_add(open);
    if (!l) {
        e = ERROR_NO_MEMORY;
    } else if (l->thread == thread_self()) {
        e = ERROR_BAD_REQUEST;
    } else if (l->thread || l->waiting > 0) {
        must_wait = true;
        l->waiting++; /* so it stays */
    } else { /* free: without waits.c, whose four locks take 12 us on the Nano */
        l->turn = true;
        become_holder(l, process, path, last_holder_died);
    }
    unlock(&list_lock);

    if (must_wait)
        e = take_in_turn(l, process, path, limit_ms, last_holder_died);
    if (e == OK)
        places_hold(open); /* or another thing could get its address, and with it this lock. Until here the caller
                            * has it open */
    return e;
}

/* ---- Giving it back ---- */

Error resource_unlock(OpenResource *open)
{
    lock(&list_lock);
    HeldLock *l = find(open);
    bool mine = l && l->thread == thread_self();
    if (mine)
        give_back(l, false);
    unlock(&list_lock);
    if (!mine)
        return ERROR_BAD_REQUEST;
    resolver_close(open);
    return OK;
}

/* One that it still holds, now given back, or NULL. */
static OpenResource *release_one(const Process *process, const Thread *thread)
{
    OpenResource *open = NULL;

    lock(&list_lock);
    HeldLock *l = first;
    while (l && !(l->thread && l->process == process && (!thread || l->thread == thread)))
        l = l->next;
    if (l) {
        open = l->open;
        give_back(l, true);
    }
    unlock(&list_lock);
    return open;
}

void process_locks_released(const Process *process, const Thread *thread)
{
    OpenResource *open;

    while ((open = release_one(process, thread)))
        resolver_close(open);
}

/* ---- Looking ---- */

LookResult locks_look_holder(const OpenResource *open, int *process, const Thread **thread)
{
    LookWalk walk = { .left = LOOK_MOST }, holder = { .left = 1 };
    LookResult result = LOOK_NONE;
    bool locked = look_lock(&list_lock);

    const HeldLock *l = first;
    while (look_at(&walk, l, sizeof *l) && l->open != open)
        l = l->next;
    if (walk.damaged) {
        result = LOOK_DAMAGED;
    } else if (l && l->thread) {
        /* It gives its locks back before it goes away, for which it needs the lock of this list. */
        result = look_at(&holder, l->process, sizeof *l->process) ? LOOK_OK : LOOK_DAMAGED;
        *thread = l->thread;
        if (result == LOOK_OK)
            *process = l->process->number;
    }
    look_unlock(&list_lock, locked);
    return result;
}

LookResult locks_look(const Process *process, const Thread *thread, size_t index, char path[LOOK_PATH_SIZE])
{
    LookWalk walk = { .left = LOOK_MOST };
    bool locked = look_lock(&list_lock);

    const HeldLock *l = first;
    while (look_at(&walk, l, sizeof *l) &&
           !(l->thread == thread && l->process == process && index-- == 0))
        l = l->next;
    LookResult result = walk.damaged ? LOOK_DAMAGED : l ? LOOK_OK : LOOK_NONE;
    if (result == LOOK_OK)
        memcpy(path, l->path, sizeof l->path);
    look_unlock(&list_lock, locked);
    return result;
}

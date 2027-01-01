#include "handles.h"

#include <string.h>

#include "block.h"
#include "database.h"
#include "kernel.h"
#include "log.h"
#include "look.h"
#include "process_internal.h"
#include "stream.h"

#define FIRST_PLACES 8
#define MOST_PLACES 0xffff /* so that -1 is never a handle */

struct Shared {
    HandleType type;
    void *open;
    unsigned users; /* a handle is one, and each call in progress another. The last one closes it */
    char path[];
};

static Lock handles_lock; /* covers all tables, all uses, and the users of each Shared */
static HandleUse *uses;   /* the calls in progress, of all programs */

void handles_init(void)
{
    lock_init(&handles_lock);
}

/* ---- The table. With the lock held ---- */

static long handle_of(size_t place, uint16_t count)
{
    return (long)((uint32_t)count << 16 | (uint32_t)place);
}

static HandlePlace *find(Handles *handles, long handle)
{
    size_t i = (unsigned long)handle & 0xffff;

    if (i >= handles->size)
        return NULL;
    HandlePlace *place = &handles->places[i];
    return place->shared && handle_of(i, place->count) == handle ? place : NULL;
}

static bool grow(Handles *handles)
{
    size_t size = handles->size ? handles->size * 2 : FIRST_PLACES;

    if (size > MOST_PLACES)
        size = MOST_PLACES;
    HandlePlace *places = size > handles->size ? mem_alloc(size * sizeof *places) : NULL;
    if (!places)
        return false;
    memset(places, 0, size * sizeof *places);
    if (handles->places)
        memcpy(places, handles->places, handles->size * sizeof *places);
    mem_free(handles->places);
    handles->places = places;
    handles->size = size;
    return true;
}

static bool put(Handles *handles, Shared *shared, long *handle)
{
    size_t i = handles->first_free;

    while (i < handles->size && handles->places[i].shared)
        i++;
    if (i == handles->size && !grow(handles))
        return false;
    HandlePlace *place = &handles->places[i];
    place->count = place->count == UINT16_MAX ? 1 : place->count + 1;
    place->shared = shared;
    place->inherited = false;
    place->mapped = NULL;
    handles->first_free = i + 1;
    *handle = handle_of(i, place->count);
    return true;
}

/* Its wait ends. It can't be gone before handle_end or process_call_end. */
static void stop_use(HandleUse *use)
{
    use->closed = true;
    if (use->thread)
        thread_wake(use->thread);
}

/* The calls that wait on it end, and the program may no longer use its memory. */
static Shared *take(Process *process, HandlePlace *place)
{
    size_t i = (size_t)(place - process->handles.places);
    long handle = handle_of(i, place->count);
    Shared *shared = place->shared;

    place->shared = NULL;
    if (place->mapped && process->code)
        code_remove_memory(process->code, place->mapped);
    place->mapped = NULL;
    if (i < process->handles.first_free)
        process->handles.first_free = i;
    for (HandleUse *use = uses; use; use = use->next)
        if (use->process == process && use->handle == handle)
            stop_use(use);
    return shared;
}

/* ---- What is open ---- */

static Error close_open(const Shared *shared, bool abandon)
{
    switch (shared->type) {
    case HANDLE_STREAM:
        return abandon ? stream_abandon(shared->open) : stream_close(shared->open);
    case HANDLE_BLOCK:
        return abandon ? block_abandon(shared->open) : block_close(shared->open);
    case HANDLE_DATABASE:
        if (!abandon)
            return db_close(shared->open);
        db_abandon(shared->open);
        return OK;
    case HANDLE_KEYS:
        db_keys_end(shared->open);
        return OK;
    }
    kernel_crash("a handle of type %d", shared->type);
}

static bool leave_is_last(Shared *shared)
{
    lock(&handles_lock);
    bool last = --shared->users == 0;
    unlock(&handles_lock);
    return last;
}

/* Without the lock: closing can take long. */
static Error leave(Shared *shared, bool abandon)
{
    Error e = OK;

    if (leave_is_last(shared)) {
        e = close_open(shared, abandon);
        mem_free(shared);
    }
    return e;
}

/* When the program is no longer there to be told. */
static void leave_and_log(Process *process, Shared *shared, bool abandon)
{
    char name[PROCESS_NAME_SIZE];
    Error e = leave(shared, abandon);

    if (e == OK)
        return;
    process_name(process, name);
    log_error("program", "%s (%d): what it wrote couldn't be saved: %s", name, process->number, error_text(e));
}

/* ---- For another program ---- */

Shared *handle_share(Process *process, long handle)
{
    Shared *shared = NULL;

    lock(&handles_lock);
    const HandlePlace *place = find(&process->handles, handle);
    if (place && place->shared->type != HANDLE_KEYS) {
        shared = place->shared;
        shared->users++;
    }
    unlock(&handles_lock);
    return shared;
}

void shared_leave(Process *process, Shared *shared)
{
    leave_and_log(process, shared, false);
}

bool handle_inherit(Process *process, Shared *shared, long *handle)
{
    lock(&handles_lock);
    bool added = put(&process->handles, shared, handle);
    if (added) {
        shared->users++;
        find(&process->handles, *handle)->inherited = true;
    }
    unlock(&handles_lock);
    return added;
}

Error handle_add_shared(Process *process, Shared *shared, long *handle)
{
    lock(&handles_lock);
    bool added = put(&process->handles, shared, handle);
    unlock(&handles_lock);
    return added ? OK : ERROR_NO_MEMORY;
}

void shared_end(Shared *shared, bool save)
{
    if (!leave_is_last(shared))
        return;
    Error e = close_open(shared, !save);
    if (e != OK)
        log_error("program", "%s, which was given: what was written couldn't be saved: %s", shared->path,
                  error_text(e));
    mem_free(shared);
}

HandleType shared_type(const Shared *shared)
{
    return shared->type;
}

bool shared_may_write(const Shared *shared)
{
    return shared->type == HANDLE_STREAM  ? stream_may_write(shared->open)
           : shared->type == HANDLE_BLOCK ? block_may_write(shared->open)
                                          : db_may_write(shared->open);
}

void handles_move(Process *to, Process *from)
{
    lock(&handles_lock);
    to->handles.places = from->handles.places;
    to->handles.size = from->handles.size;
    to->handles.first_free = from->handles.first_free;
    from->handles = (Handles){ 0 };
    unlock(&handles_lock);
}

bool handle_still_inherited(Process *process, long handle, HandleType *type)
{
    lock(&handles_lock);
    const HandlePlace *place = find(&process->handles, handle);
    bool still = place && place->inherited;
    if (still)
        *type = place->shared->type;
    unlock(&handles_lock);
    return still;
}

/* ---- Looking ---- */

Shared *handle_used_by(const Process *process, const Thread *thread)
{
    Shared *shared = NULL;

    lock(&handles_lock);
    for (const HandleUse *use = uses; use; use = use->next) /* the newest first */
        if (use->process == process && use->thread == thread)
            shared = use->shared;
    if (shared)
        shared->users++;
    unlock(&handles_lock);
    return shared;
}

const char *shared_path(const Shared *shared)
{
    return shared->path;
}

LookResult handles_look_used(const Process *process, const Thread *thread, char path[LOOK_PATH_SIZE],
                             size_t *more)
{
    LookWalk walk = { .left = LOOK_MOST };
    const Shared *first = NULL;
    size_t count = 0;
    bool locked = look_lock(&handles_lock);

    for (const HandleUse *use = uses; look_at(&walk, use, sizeof *use); use = use->next)
        if (use->process == process && use->thread == thread && use->shared) {
            first = use->shared;
            count++;
        }
    LookResult result = walk.damaged ? LOOK_DAMAGED : first ? LOOK_OK : LOOK_NONE;
    if (result == LOOK_OK && !look_path(path, first->path))
        result = LOOK_DAMAGED;
    look_unlock(&handles_lock, locked);
    if (result == LOOK_OK)
        *more = count - 1;
    return result;
}

/* With the lock held, or after a crash. */
static LookResult look_at_place(const HandlePlace *place, ProcessOpenThing *thing)
{
    LookWalk walk = { .left = 1 };
    const Shared *shared = place->shared;

    if (!look_at(&walk, shared, sizeof *shared) || shared->type < HANDLE_STREAM ||
        shared->type > HANDLE_KEYS || !look_path(thing->path, shared->path))
        return LOOK_DAMAGED;
    thing->type = shared->type;
    thing->inherited = place->inherited;
    return LOOK_OK;
}

LookResult handles_look(const Process *process, size_t index, ProcessOpenThing *thing)
{
    const Handles *handles = &process->handles;
    LookWalk walk = { .left = 1 };
    LookResult result = LOOK_NONE;
    bool locked = look_lock(&handles_lock);

    if (handles->size > MOST_PLACES ||
        (handles->size && !look_at(&walk, handles->places, handles->size * sizeof *handles->places)))
        result = LOOK_DAMAGED;
    for (size_t i = 0; result == LOOK_NONE && i < handles->size; i++)
        if (handles->places[i].shared && index-- == 0)
            result = look_at_place(&handles->places[i], thing);
    look_unlock(&handles_lock, locked);
    return result;
}

/* ---- For the calls ---- */

Error handle_add(Process *process, HandleType type, void *open, const char *path, long *handle)
{
    size_t path_size = strlen(path) + 1;
    Shared *shared = mem_alloc(sizeof *shared + path_size);

    if (!shared)
        return ERROR_NO_MEMORY;
    *shared = (Shared){ .type = type, .open = open, .users = 1 };
    memcpy(shared->path, path, path_size);
    lock(&handles_lock);
    bool added = put(&process->handles, shared, handle);
    unlock(&handles_lock);
    if (!added)
        mem_free(shared);
    return added ? OK : ERROR_NO_MEMORY;
}

bool handle_is_keys(Process *process, long handle)
{
    lock(&handles_lock);
    const HandlePlace *place = find(&process->handles, handle);
    bool is = place && place->shared->type == HANDLE_KEYS;
    unlock(&handles_lock);
    return is;
}

/* With the lock. place: NULL if the handle is wrong. */
static Error begin_use(Process *process, long handle, const HandlePlace *place, void **open)
{
    Handles *handles = &process->handles;
    HandleUse *use = NULL;
    Error e = ERROR_BAD_REQUEST;

    if (place) {
        use = handles->use.process ? mem_alloc(sizeof *use) : &handles->use;
        e = use ? OK : ERROR_NO_MEMORY;
    }
    if (use) {
        *use = (HandleUse){ .thread = thread_self(), .process = process, .handle = handle,
                            .shared = place->shared, .next = uses };
        uses = use;
        use->shared->users++;
        *open = use->shared->open;
    }
    return e;
}

Error handle_begin(Process *process, long handle, HandleType type, void **open)
{
    lock(&handles_lock);
    const HandlePlace *place = find(&process->handles, handle);
    if (place && place->shared->type != type)
        place = NULL;
    Error e = begin_use(process, handle, place, open);
    unlock(&handles_lock);
    return e;
}

Error handle_begin_any(Process *process, long handle, HandleType *type, void **open)
{
    lock(&handles_lock);
    const HandlePlace *place = find(&process->handles, handle);
    if (place && place->shared->type == HANDLE_KEYS)
        place = NULL;
    Error e = begin_use(process, handle, place, open);
    if (e == OK)
        *type = place->shared->type;
    unlock(&handles_lock);
    return e;
}

void handle_end(Process *process, long handle)
{
    const Thread *self = thread_self();
    HandleUse **link = &uses;

    lock(&handles_lock);
    while (*link && !((*link)->process == process && (*link)->handle == handle &&
                      (*link)->thread == self))
        link = &(*link)->next;
    HandleUse *use = *link;
    if (!use)
        kernel_crash("handle_end without handle_begin");
    Shared *shared = use->shared;
    *link = use->next;
    if (use == &process->handles.use)
        use->process = NULL;
    else
        mem_free(use);
    unlock(&handles_lock);
    leave_and_log(process, shared, false);
}

const char *handle_path(Process *process, long handle)
{
    const Thread *self = thread_self();
    const HandleUse *use;

    lock(&handles_lock);
    for (use = uses; use; use = use->next)
        if (use->process == process && use->handle == handle && use->thread == self)
            break;
    unlock(&handles_lock);
    if (!use)
        kernel_crash("handle_path without handle_begin");
    return use->shared->path;
}

Error handle_add_memory(Process *process, long handle, void *memory, size_t size, bool write)
{
    Error e = OK;

    lock(&handles_lock);
    HandlePlace *place = find(&process->handles, handle);
    if (!place) {
        e = ERROR_STOPPED;
    } else if (!place->mapped) {
        e = code_add_memory(process->code, memory, size, write);
        if (e == OK) {
            place->mapped = memory;
            place->mapped_size = size;
        }
    }
    unlock(&handles_lock);
    return e;
}

/* ---- The program's memory during a call ---- */

/* The block that the program mapped there, or NULL. With the lock. */
static Shared *find_mapped(const Handles *handles, const void *p)
{
    uintptr_t at = (uintptr_t)p;

    for (size_t i = 0; i < handles->size; i++) {
        const HandlePlace *place = &handles->places[i];
        uintptr_t start = (uintptr_t)place->mapped;

        if (start && at >= start && at - start < place->mapped_size)
            return place->shared;
    }
    return NULL;
}

bool memory_hold(ProcessThread *thread, const void *p, size_t size, bool write)
{
    Handles *handles = &thread->process->handles;

    if (size == 0)
        return true;
    if (thread->held_count == HELD_MOST)
        kernel_crash("memory_hold: more than %d in one call", HELD_MOST);
    /* The lock keeps the block from being closed, and the thread whose stack it is from going on in
     * memory_stack_is_held, between the check and the note of it. */
    lock(&handles_lock);
    bool owned = code_owns_memory(p, size, write);
    if (owned) {
        HeldMemory *held = &thread->held[thread->held_count++];

        *held = (HeldMemory){ .start = p, .block = find_mapped(handles, p), .next = handles->held };
        handles->held = held;
        if (held->block)
            held->block->users++;
    }
    unlock(&handles_lock);
    return owned;
}

void memory_let_go(ProcessThread *thread, int keep)
{
    while (thread->held_count > keep) {
        const HeldMemory *held = &thread->held[--thread->held_count];
        HeldMemory **link = &thread->process->handles.held;

        lock(&handles_lock);
        while (*link != held)
            link = &(*link)->next;
        *link = held->next;
        unlock(&handles_lock);
        if (held->block)
            leave_and_log(thread->process, held->block, false);
    }
}

bool memory_stack_is_held(const Process *process)
{
    bool is_held = false;

    lock(&handles_lock);
    for (const HeldMemory *held = process->handles.held; held && !is_held; held = held->next)
        is_held = code_stack_has(held->start);
    unlock(&handles_lock);
    return is_held;
}

/* ---- Closing ---- */

Error handle_close(Process *process, long handle, HandleType type)
{
    lock(&handles_lock);
    HandlePlace *place = find(&process->handles, handle);
    Shared *shared = place && place->shared->type == type ? take(process, place) : NULL;
    unlock(&handles_lock);
    return shared ? leave(shared, false) : ERROR_BAD_REQUEST;
}

/* Takes the first one from *place on, which moves past it. NULL: there are no more. */
static Shared *take_next(Process *process, size_t *place, bool only_keys)
{
    Handles *handles = &process->handles;
    Shared *shared = NULL;

    lock(&handles_lock);
    for (; *place < handles->size && !shared; ++*place) {
        const Shared *here = handles->places[*place].shared;

        if (here && (!only_keys || here->type == HANDLE_KEYS))
            shared = take(process, &handles->places[*place]);
    }
    unlock(&handles_lock);
    return shared;
}

/* Only the listings, or all. */
static void close_all(Process *process, bool only_keys, bool abandon)
{
    size_t place = 0;
    Shared *shared;

    while ((shared = take_next(process, &place, only_keys)))
        leave_and_log(process, shared, abandon);
}

void handles_abandon_all(Process *process)
{
    close_all(process, true, true); /* each holds its database */
    close_all(process, false, true);
}

void handles_close_all(Process *process, bool abandon)
{
    Handles *handles = &process->handles;

    close_all(process, true, abandon);
    close_all(process, false, abandon);
    lock(&handles_lock);
    mem_free(handles->places);
    handles->places = NULL;
    handles->size = handles->first_free = 0;
    unlock(&handles_lock);
}

/* ---- Calls of a module, whatever they wait for ---- */

void process_call_begin(Process *process, HandleUse *call)
{
    *call = (HandleUse){ .thread = thread_self(), .process = process };
    lock(&handles_lock);
    call->next = uses;
    uses = call;
    unlock(&handles_lock);
}

void process_call_end(HandleUse *call)
{
    HandleUse **link = &uses;

    lock(&handles_lock);
    while (*link != call)
        link = &(*link)->next;
    *link = call->next;
    unlock(&handles_lock);
}

/* 0 is never the number of a handle. */
void process_stop_calls(Process *process)
{
    lock(&handles_lock);
    for (HandleUse *use = uses; use; use = use->next)
        if (use->process == process && !use->handle)
            stop_use(use);
    unlock(&handles_lock);
}

bool handle_was_closed(void)
{
    const Thread *self = thread_self();
    bool closed = false;

    lock(&handles_lock);
    for (const HandleUse *use = uses; use && !closed; use = use->next)
        closed = use->thread == self && use->closed;
    unlock(&handles_lock);
    return closed;
}

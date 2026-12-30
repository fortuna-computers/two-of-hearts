/* What a program and its threads are doing, for kshell. One lock at a time, since there is no order between
 * them: what changes meanwhile shows as it was or as it is. */
#include "look.h"

#include <string.h>

#include "locks.h"
#include "part.h"
#include "process_internal.h"
#include "resolver/waits.h"

#define PATH_MOST 4096 /* bytes of a path, after a crash */
#define TRIES 10

/* ---- For the other files ---- */

bool look_lock(Lock *l)
{
    if (part_after_crash())
        return false;
    lock(l);
    return true;
}

void look_unlock(Lock *l, bool locked)
{
    if (locked)
        unlock(l);
}

bool look_at(LookWalk *walk, const void *item, size_t size)
{
    if (!item)
        return false;
    if (!part_after_crash())
        return true;
    walk->damaged = walk->left == 0 || (uintptr_t)item % _Alignof(void *) != 0 ||
                    !mem_accessible(item, size, false);
    if (walk->damaged)
        return false;
    walk->left--;
    return true;
}

static bool measure(const char *path, size_t *length)
{
    if (!part_after_crash()) {
        *length = strlen(path);
        return true;
    }
    for (*length = 0; *length < PATH_MOST; ++*length) {
        if (!mem_accessible(path + *length, 1, false))
            return false;
        if (!path[*length])
            return true;
    }
    return false;
}

bool look_path(char to[LOOK_PATH_SIZE], const char *path)
{
    static const char cut[] = "...";
    size_t length, room = LOOK_PATH_SIZE - 1, start = 0;

    if (!measure(path, &length))
        return false;
    if (length > room) {
        room -= sizeof cut - 1;
        start = length - room;
        while (((unsigned char)path[start] & 0xc0) == 0x80) /* inside a character of UTF-8 */
            start++;
        memcpy(to, cut, sizeof cut - 1);
        to += sizeof cut - 1;
    }
    memcpy(to, path + start, length - start);
    to[length - start] = '\0';
    return true;
}

/* ---- A program ---- */

LookResult process_details(int number, ProcessDetails *details)
{
    Process *process;
    LookResult result = process_use_to_look(number, &process);

    if (result != LOOK_OK)
        return result;
    process_look_details(process, &details->paused, &details->memory);
    result = memory_more_look(process, &details->pieces, &details->pieces_memory);
    process_leave_looked(process);
    return result;
}

LookResult process_open_thing(int number, size_t index, ProcessOpenThing *thing)
{
    Process *process;
    LookResult result = process_use_to_look(number, &process);

    if (result != LOOK_OK)
        return result;
    result = handles_look(process, index, thing);
    process_leave_looked(process);
    return result;
}

/* ---- A thread ---- */

/* Who has the lock that it waits for. */
static LookResult look_holder(const OpenResource *wanted, ProcessThreadDetails *details)
{
    const Thread *thread;
    Process *process;
    int number;
    LookResult result = locks_look_holder(wanted, &number, &thread);

    if (result == LOOK_OK)
        result = process_use_to_look(number, &process);
    if (result != LOOK_OK)
        return result == LOOK_NONE ? LOOK_OK : result; /* nobody any more */
    if (!process->module)
        result = process_thread_find(process, thread, &details->holder_thread);
    if (result == LOOK_OK)
        details->holder = number;
    process_leave_looked(process);
    return result == LOOK_NONE ? LOOK_OK : result;
}

/* A wait and the lock that it is for, both of the same moment. */
static LookResult look_wait(const Process *process, int number, ThreadMoment *moment, bool *waits,
                            uint64_t *since_us)
{
    const OpenResource *wanted;
    bool damaged;
    int tries = 0;
    LookResult result = process_thread_moment(process, number, moment);

    if (result != LOOK_OK)
        return result;
    do {
        wanted = moment->wants_lock;
        *waits = waits_since(moment->thread, since_us, &damaged);
        if (damaged)
            return LOOK_DAMAGED;
        result = process_thread_moment(process, number, moment);
    } while (result == LOOK_OK && moment->wants_lock != wanted && ++tries < TRIES);
    return result;
}

static LookResult look_thread(const Process *process, int number, ProcessThreadDetails *details)
{
    ThreadMoment moment;
    bool waits;
    uint64_t since_us = 0;
    LookResult result = look_wait(process, number, &moment, &waits, &since_us);

    if (result != LOOK_OK)
        return result;
    *details = (ProcessThreadDetails){ .has_position = moment.has_position, .position = moment.position };
    if (moment.sleeping) {
        details->wait = THREAD_WAITS_TIME;
        details->since_us = moment.sleeping_since;
        return LOOK_OK;
    }
    if (!waits)
        return LOOK_OK;
    details->wait = moment.wants_lock ? THREAD_WAITS_LOCK : THREAD_WAITS_THING;
    details->since_us = since_us;
    if (handles_look_used(process, moment.thread, details->path, &details->more) == LOOK_DAMAGED)
        return LOOK_DAMAGED;
    return moment.wants_lock ? look_holder(moment.wants_lock, details) : LOOK_OK;
}

LookResult process_thread_details(int number, int thread, ProcessThreadDetails *details)
{
    Process *process;
    LookResult result = process_use_to_look(number, &process);

    if (result != LOOK_OK)
        return result;
    result = look_thread(process, thread, details);
    process_leave_looked(process);
    return result;
}

LookResult process_thread_lock(int number, int thread, size_t index, char path[LOOK_PATH_SIZE])
{
    ThreadMoment moment;
    Process *process;
    LookResult result = process_use_to_look(number, &process);

    if (result != LOOK_OK)
        return result;
    result = process_thread_moment(process, thread, &moment);
    if (result == LOOK_OK)
        result = locks_look(process, moment.thread, index, path);
    process_leave_looked(process);
    return result;
}

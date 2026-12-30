/* The calls for anything that is open: waiting, saving now, what it is, and its lock. */
#include <string.h>

#include "block.h"
#include "calls.h"
#include "database.h"
#include "handles.h"
#include "locks.h"
#include "platform.h"
#include "program-memory.h"
#include "resource-info.h"
#include "stream.h"
#include "wait.h"

Error process_close(Process *process, long handle, HandleType type)
{
    return error_for_program(handle_close(process, handle, type));
}

/* ---- Waiting ---- */

/* For res_wait with nothing to wait for. Without the resolver, which may not be there. */
static Error only_sleep(Process *process, uint32_t ms)
{
    uint64_t now = time_now_us(), end = now + (uint64_t)ms * 1000;

    while (!process_is_leaving(process) && (ms == FOREVER || now < end)) {
        if (handle_was_closed()) /* here only by process_stop_calls */
            return ERROR_GONE;
        if (process_interrupt_waits())
            return ERROR_INTERRUPTED;
        thread_sleep(ms == FOREVER ? FOREVER : (uint32_t)((end - now + 999) / 1000));
        now = time_now_us();
    }
    return ERROR_TIME_LIMIT;
}

/* Begins to use one of them. After an error there is nothing to end. */
static Error begin_wait(Process *process, const Wait *wait, StreamWait *stream)
{
    HandleType type;
    void *open;

    if (wait->wanted != WAIT_READ && wait->wanted != WAIT_WRITE)
        return ERROR_BAD_REQUEST;
    Error e = handle_begin_any(process, (long)wait->handle, &type, &open);
    if (e == OK && type != HANDLE_STREAM) {
        handle_end(process, (long)wait->handle);
        e = ERROR_WRONG_TYPE;
    }
    if (e == OK)
        *stream = (StreamWait){ .stream = open, .wanted = wait->wanted };
    return e;
}

/* If another thread closes any of the handles, the wait ends, as in all the calls (handle_begin). */
static Error wait_streams(Process *process, Wait *waits, int count, uint32_t limit_ms)
{
    StreamWait streams[WAIT_MOST];
    Error e = OK;
    int begun = 0;

    while (begun < count && (e = begin_wait(process, &waits[begun], &streams[begun])) == OK)
        begun++;
    if (e == OK)
        e = stream_wait(streams, count, limit_ms);
    for (int i = 0; i < count; i++)
        waits[i].ready = e == OK && streams[i].ready;
    for (int i = 0; i < begun; i++)
        handle_end(process, (long)waits[i].handle);
    return e;
}

Error process_res_wait(Process *process, Wait *waits, int count, uint32_t limit_ms)
{
    if (count < 0 || count > WAIT_MOST)
        return ERROR_BAD_REQUEST;
    if (count == 0)
        return only_sleep(process, limit_ms);
    return error_for_program(wait_streams(process, waits, count, limit_ms));
}

long call_res_wait(ProcessThread *thread, const long args[6])
{
    Wait *to = (Wait *)args[0], waits[WAIT_MOST];
    int count = (int)args[1];
    uint32_t limit_ms = (uint32_t)args[2];

    if (count <= 0 || count > WAIT_MOST) { /* nothing to copy, and perhaps wrong */
        process_thread_sleeps(thread, true);
        Error slept = process_res_wait(thread->process, NULL, count, limit_ms);
        process_thread_sleeps(thread, false);
        return slept;
    }
    size_t size = (size_t)count * sizeof *waits;
    if (!process_memory_ok(thread, to, size, true) || !copy_in(thread, waits, to, size))
        return 0;
    Error e = process_res_wait(thread->process, waits, count, limit_ms);
    for (int i = 0; i < count; i++) /* only this: another thread may have changed the rest */
        if (!copy_out(thread, &to[i].ready, &waits[i].ready, sizeof to[i].ready))
            return 0;
    return e;
}

/* ---- Saving ---- */

Error process_res_flush(Process *process, long handle, int *bad_line)
{
    HandleType type;
    void *open;
    Error e = handle_begin_any(process, handle, &type, &open);

    *bad_line = 0;
    if (e == OK) {
        e = type == HANDLE_STREAM  ? stream_flush(open, bad_line)
            : type == HANDLE_BLOCK ? block_flush(open, bad_line)
                                   : db_flush(open);
        handle_end(process, handle);
    }
    return error_for_program(e);
}

long call_res_flush(ProcessThread *thread, const long args[6])
{
    int *to = (int *)args[1], bad_line;
    Error e = process_res_flush(thread->process, args[0], &bad_line);

    if (to)
        copy_out(thread, to, &bad_line, sizeof bad_line);
    return e;
}

/* ---- What it is ---- */

static Error details_of(HandleType type, void *open, Details *details)
{
    return type == HANDLE_STREAM  ? stream_info(open, details)
           : type == HANDLE_BLOCK ? block_info(open, details)
                                  : db_info(open, details);
}

/* Something of another type is open, a listing of keys. */
static bool is_keys(Process *process, long handle)
{
    void *open;
    bool is = handle_begin(process, handle, HANDLE_KEYS, &open) == OK;

    if (is)
        handle_end(process, handle);
    return is;
}

/* Field by field, since Details may change and this may not. The gaps are zeros too, so that nothing of the
 * kernel's memory goes to the program. */
static void fill_info(ResourceInfo *info, const Details *details, char *path, size_t path_size)
{
    memset(info, 0, sizeof *info);
    info->type = details->type;
    info->size = details->size;
    info->changed = details->changed;
    info->executable = details->executable;
    info->read_only = details->read_only;
    info->id = details->id;
    info->device = details->device;
    info->path = path;
    info->path_size = path_size;
}

long call_res_info(ProcessThread *thread, const long args[6])
{
    ResourceInfo *to = (ResourceInfo *)args[1], info;
    Details details = { 0 };
    HandleType type;
    void *open;
    size_t needed = 0;

    if (!process_memory_ok(thread, to, sizeof *to, true) || !copy_in(thread, &info, to, sizeof info) ||
        (info.path && !process_memory_ok(thread, info.path, info.path_size, true)))
        return 0;
    Error e = handle_begin_any(thread->process, args[0], &type, &open);
    if (e == OK) {
        const char *path = handle_path(thread->process, args[0]);

        e = details_of(type, open, &details);
        needed = strlen(path) + 1;
        if (info.path && needed <= info.path_size)
            copy_out(thread, info.path, path, needed);
        else if (info.path && e == OK)
            e = ERROR_BAD_REQUEST;
        handle_end(thread->process, args[0]);
    } else if (e == ERROR_BAD_REQUEST && is_keys(thread->process, args[0])) {
        e = ERROR_WRONG_TYPE;
    }
    fill_info(&info, &details, info.path, needed);
    copy_out(thread, to, &info, sizeof info);
    return error_for_program(e);
}

/* ---- Its lock ---- */

static OpenResource *resource_of(HandleType type, const void *open)
{
    return type == HANDLE_STREAM  ? stream_resource(open)
           : type == HANDLE_BLOCK ? block_resource(open)
                                  : database_resource(open);
}

long call_res_lock(ProcessThread *thread, const long args[6])
{
    bool *to = (bool *)args[2], died = false;
    HandleType type;
    void *open;

    if (to && !process_memory_ok(thread, to, sizeof *to, true))
        return 0;
    Error e = handle_begin_any(thread->process, args[0], &type, &open);
    if (e == OK) {
        OpenResource *resource = resource_of(type, open);

        atomic_store(&thread->wants_lock, resource);
        e = resource_lock(thread->process, resource, handle_path(thread->process, args[0]), (uint32_t)args[1],
                          &died);
        atomic_store(&thread->wants_lock, NULL);
        handle_end(thread->process, args[0]);
    }
    if (to)
        copy_out(thread, to, &died, sizeof died);
    return error_for_program(e);
}

long call_res_unlock(ProcessThread *thread, const long args[6])
{
    HandleType type;
    void *open;
    Error e = handle_begin_any(thread->process, args[0], &type, &open);

    if (e == OK) {
        e = resource_unlock(resource_of(type, open));
        handle_end(thread->process, args[0]);
    }
    return error_for_program(e);
}

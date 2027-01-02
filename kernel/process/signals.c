#include "signals.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "memory-stream.h"
#include "platform.h"
#include "process_internal.h"

#define QUEUE_SIZE 4096

/* Covers the Signals of every program, so that none ends while the kernel writes to it. The locks of the list
 * and of the streams are taken inside it. */
static Lock signals_lock;

void signals_init(void)
{
    lock_init(&signals_lock);
}

static const char stop[] = "stop";

static bool is_stop(const void *message, size_t size)
{
    return size == sizeof stop - 1 && memcmp(message, stop, size) == 0;
}

/* The stream asks before each message goes in. Its owner is the program's number and not its address, since
 * who has the stream open can still write while the program goes away. */
static Error check_message(void *owner, const void *message, size_t size, bool *keep)
{
    *keep = true;
    if (!is_stop(message, size))
        return OK;
    return process_ask_stop((int)(intptr_t)owner, keep);
}

/* Only once it is in, or the program's function would find nothing. */
static void message_arrived(void *owner, const void *message, size_t size)
{
    process_interrupt((int)(intptr_t)owner, is_stop(message, size));
}

/* With the lock held. */
static Error need_stream(Process *process)
{
    const MemoryStreamOptions options = {
        .message = SIGNAL_SIZE, .queue = QUEUE_SIZE,
        .check = check_message, .arrived = message_arrived,
        .owner = (void *)(intptr_t)process->number,
    };

    if (process->signals.ended)
        return ERROR_GONE;
    return process->signals.stream ? OK : memory_stream_create(&options, &process->signals.stream);
}

/* once: not if the same message waits there already. */
static Error write_message(Process *process, const char *message, bool once)
{
    size_t written;

    lock(&signals_lock);
    Error e = need_stream(process);
    if (e == OK && !(once && memory_stream_has(process->signals.stream, message, strlen(message))))
        e = memory_stream_write(process->signals.stream, "", message, strlen(message), &written);
    unlock(&signals_lock);
    return e;
}

static void log_lost(Process *process, const char *message, Error e)
{
    char name[PROCESS_NAME_SIZE];

    process_name(process, name);
    log_error("program", "%s (%d) didn't get the message \"%s\": %s", name, process_number(process), message,
              e == ERROR_NOTHING_NOW ? "its signals are full" : error_text(e));
}

Error process_tell(int number, const char *message)
{
    bool keep;
    /* Also asked by the stream, but a "stop" that ends the program needs no memory for one. */
    Error e = check_message((void *)(intptr_t)number, message, strlen(message), &keep);

    if (e != OK || !keep)
        return e;
    Process *process = process_use(number);
    if (!process)
        return ERROR_GONE;
    e = write_message(process, message, false);
    if (e != OK && e != ERROR_GONE)
        log_lost(process, message, e);
    process_leave(process);
    return e;
}

Error process_tell_listener(int number, const char *message)
{
    Process *process = process_use(number);
    Error e = OK;

    if (!process)
        return OK;
    if (process_reads_signals(process))
        e = write_message(process, message, true); /* or many of them would leave no room for a "stop" */
    if (e == ERROR_GONE || e == ERROR_NOTHING_NOW)
        e = OK;
    if (e != OK)
        log_lost(process, message, e);
    process_leave(process);
    return e;
}

void signals_tell_end(int parent, int number, const ProcessEnd *end)
{
    char message[SIGNAL_SIZE];

    if (!parent)
        return;
    if (end->reason == PROCESS_FINISHED)
        snprintf(message, sizeof message, "ended %d %d", number, end->result);
    else
        snprintf(message, sizeof message, "ended %d %s", number,
                 end->reason == PROCESS_CRASHED ? "crash" : "stopped");
    process_tell(parent, message);
}

Error signals_open(Process *process, unsigned how, Resource **resource)
{
    if (how & OPEN_NEW)
        return ERROR_FILE_EXISTS;
    lock(&signals_lock);
    Error e = need_stream(process);
    if (e == OK) {
        *resource = process->signals.stream;
        memory_stream_use(*resource);
    }
    unlock(&signals_lock);
    if (e == OK && !(how & OPEN_WRITE) && process_self() == process)
        process_answers_stop(process);
    return e;
}

bool signals_has_stop(Process *process)
{
    lock(&signals_lock);
    Resource *stream = process->signals.stream;
    bool has = stream && memory_stream_has(stream, stop, sizeof stop - 1);
    unlock(&signals_lock);
    return has;
}

bool signals_is_empty(Process *process)
{
    lock(&signals_lock);
    Resource *stream = process->signals.stream;
    bool empty = !stream || memory_stream_is_empty(stream);
    unlock(&signals_lock);
    return empty;
}

static void drop_stream(Process *process, bool ended)
{
    lock(&signals_lock);
    if (process->signals.stream)
        memory_stream_end(process->signals.stream);
    process->signals = (Signals){ .ended = ended };
    unlock(&signals_lock);
}

void signals_end(Process *process)
{
    drop_stream(process, true);
}

void signals_empty(Process *process)
{
    drop_stream(process, false);
}

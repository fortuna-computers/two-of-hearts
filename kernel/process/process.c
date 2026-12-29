#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "module.h"
#include "part.h"
#include "platform_limits.h"
#include "process_internal.h"
#include "start-memory.h"

#define SLOW_STOP_US 10000000
#define MOST_LISTED 1000

static Lock processes_lock; /* covers the list, the next two and part of each program */
static Process *processes;
static int last_number;
static bool all_paused;
static atomic_bool initialized;
static atomic_bool stopping; /* processes_end was called, perhaps before processes_init */

void processes_init(void)
{
    lock_init(&processes_lock);
    atomic_store(&initialized, true);
}

MODULE(processes_init);

/* ---- Ending. All with the lock held ---- */

/* The first one to ask decides what is reported. */
static bool begin_end(Process *process, ProcessEnd end)
{
    if (atomic_load(&process->ending))
        return false;
    process->end = end;
    atomic_store(&process->ending, true); /* before code_stop, which wakes the call */
    code_stop(process->thread);
    return true;
}

static void stop_locked(Process *process)
{
    begin_end(process, (ProcessEnd){ .reason = PROCESS_STOPPED });
}

static Process *find(int number)
{
    Process *process = processes;

    while (process && process->number != number)
        process = process->next;
    return process;
}

static void remove_from_list(Process *process)
{
    Process **link = &processes;

    while (*link != process)
        link = &(*link)->next;
    *link = process->next;
}

/* ---- For the calls ---- */

Process *process_self(void)
{
    const Thread *self = thread_self();

    lock(&processes_lock);
    Process *process = processes;
    while (process && process->thread != self)
        process = process->next;
    unlock(&processes_lock);
    return process;
}

void process_finish(Process *process, int result)
{
    lock(&processes_lock);
    begin_end(process, (ProcessEnd){ .reason = PROCESS_FINISHED, .result = result });
    unlock(&processes_lock);
}

void process_crash(Process *process, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    lock(&processes_lock);
    if (begin_end(process, (ProcessEnd){ .reason = PROCESS_CRASHED }))
        vsnprintf(process->crash, sizeof process->crash, format, args);
    unlock(&processes_lock);
    va_end(args);
}

/* ---- The program's thread ---- */

static void write_start(void *context, void *to)
{
    Process *process = context;

    start_memory_write(&(ProcessArguments){ .args = (const char **)process->start->args,
                                            .env = (const char **)process->start->env,
                                            .folder = process->start->folder },
                       process->number, to);
    mem_free(process->start);
    process->start = NULL;
}

static void run_process(void *arg)
{
    Process *process = arg;
    CodeEnd how;

    /* process_start_file holds it until the program is on the list, with its thread. */
    lock(&processes_lock);
    unlock(&processes_lock);

    const CodeRun run = {
        .handler = call_handle,
        .context = process,
        .start_size = process->start_size,
        .write_start = write_start,
    };
    code_run(process->code, &run, &how);
    code_unload(process->code);

    lock(&processes_lock);
    process->ended = true; /* from here on, no other thread touches this thread */
    unlock(&processes_lock);

    ProcessEnd end = { 0 };
    switch (how.reason) {
    case CODE_FINISHED:
        end = (ProcessEnd){ .reason = PROCESS_FINISHED, .result = how.result };
        break;
    case CODE_CRASHED:
        end.reason = PROCESS_CRASHED;
        log_error("program", "%s (%d) crashed: %s, in %s", process->name, process->number,
                  how.what, how.where);
        break;
    case CODE_STOPPED:
        end = process->end;
        if (end.reason == PROCESS_CRASHED)
            log_error("program", "%s (%d) crashed: %s", process->name, process->number,
                      process->crash);
        break;
    }
    mem_free(process->start); /* it was stopped before it began */
    process->ended_event(process->number, &end, process->arg);

    /* Only now, so that processes_end also waits for the event. */
    lock(&processes_lock);
    remove_from_list(process);
    unlock(&processes_lock);
    mem_free(process);
}

/* ---- Starting ---- */

/* With the lock held. After the largest number it begins again, skipping those in use. */
static int new_number(void)
{
    do
        last_number = last_number == INT_MAX ? 1 : last_number + 1;
    while (find(last_number));
    return last_number;
}

/* Puts it on the list and creates its thread. */
static CodeStatus launch(Process *process, int *number)
{
    CodeStatus status = CODE_OK;

    lock(&processes_lock);
    if (atomic_load(&stopping)) {
        status = CODE_REFUSED;
    } else {
        process->number = new_number();
        process->thread = thread_create(process->name, run_process, process, PROGRAM_STACK_SIZE,
                                        PRIORITY_NORMAL);
        if (process->thread) {
            process->next = processes;
            processes = process;
            *number = process->number;
            if (all_paused) /* before it can run: it waits for the lock */
                code_pause(process->thread);
        } else {
            status = CODE_NO_MEMORY;
        }
    }
    unlock(&processes_lock);
    return status;
}

CodeStatus process_start_file(const char *name, const void *file, size_t size,
                              const ProcessArguments *arguments, ProcessEndedEvent *ended_event,
                              void *arg, int *number)
{
    const char *only_name[] = { name, NULL };
    ProcessArguments given = arguments ? *arguments : (ProcessArguments){ 0 };

    if (!given.args)
        given.args = only_name;
    if (!given.folder)
        given.folder = "/";
    size_t start_size = start_memory_size(&given);
    if (start_size > ARGUMENTS_SIZE)
        return CODE_TOO_MANY_ARGS;

    Process *process = mem_alloc(sizeof *process);
    ProcessStart *start = mem_alloc(start_size);
    if (!process || !start) {
        mem_free(process);
        mem_free(start);
        return CODE_NO_MEMORY;
    }
    start_memory_write(&given, 0, start);
    *process = (Process){
        .ended_event = ended_event, .arg = arg, .start = start, .start_size = start_size
    };
    snprintf(process->name, sizeof process->name, "%s", name);

    CodeStatus status = code_load(name, file, size, &process->code);
    if (status == CODE_OK) {
        status = launch(process, number); /* from here on, it may have ended and be gone */
        if (status == CODE_OK)
            return CODE_OK;
        code_unload(process->code);
    }
    mem_free(start);
    mem_free(process);
    return status;
}

/* ---- Pausing ---- */

/* code_pause waits with the lock held, but never for a program that wants the lock: one that is
 * in a call counts as paused. */
void processes_pause(void)
{
    lock(&processes_lock);
    all_paused = true;
    for (Process *process = processes; process; process = process->next)
        if (!process->ended)
            code_pause(process->thread);
    unlock(&processes_lock);
}

void processes_resume(void)
{
    lock(&processes_lock);
    all_paused = false;
    for (Process *process = processes; process; process = process->next)
        if (!process->ended)
            code_resume(process->thread);
    unlock(&processes_lock);
}

/* ---- Looking ---- */

size_t processes_list(ProcessInfo *list, size_t size)
{
    size_t count = 0;

    if (!atomic_load(&initialized))
        return 0;
    bool locked = !part_after_crash(); /* then whoever holds it may never run again */
    if (locked)
        lock(&processes_lock);
    for (const Process *p = processes;
         p && count < MOST_LISTED && mem_accessible(p, sizeof *p, false); p = p->next, count++) {
        if (count >= size)
            continue;
        list[count] = (ProcessInfo){
            .number = p->number, .thread = p->thread, .ending = atomic_load(&p->ending)
        };
        memcpy(list[count].name, p->name, sizeof list[count].name - 1);
    }
    if (locked)
        unlock(&processes_lock);
    return count;
}

/* ---- Stopping ---- */

bool process_end(int number)
{
    lock(&processes_lock);
    Process *process = find(number);
    bool found = process && !process->ended;
    if (found)
        stop_locked(process);
    unlock(&processes_lock);
    return found;
}

void processes_end(void)
{
    uint64_t start = time_now_us();
    bool logged = false;

    /* In this order: processes_init may be running now. */
    atomic_store(&stopping, true);
    if (!atomic_load(&initialized))
        return;

    lock(&processes_lock);
    for (Process *process = processes; process; process = process->next)
        if (!process->ended)
            stop_locked(process);
    while (processes) {
        if (!logged && time_now_us() - start > SLOW_STOP_US) {
            log_error("program", "%s (%d) doesn't end", processes->name, processes->number);
            logged = true;
        }
        unlock(&processes_lock);
        thread_sleep(1);
        lock(&processes_lock);
    }
    unlock(&processes_lock);
}

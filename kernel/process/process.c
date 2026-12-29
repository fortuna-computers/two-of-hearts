#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "locks.h"
#include "log.h"
#include "module.h"
#include "names.h"
#include "part.h"
#include "platform_limits.h"
#include "process_internal.h"
#include "resolver/waits.h"
#include "start-memory.h"
#include "utilities/utf8.h"

#define SLOW_STOP_US 10000000
#define MOST_LISTED 1000

static Lock processes_lock; /* covers the list, the next two and part of each program */
static Process *processes;
static int last_number;
static bool all_paused;
static atomic_bool initialized;
static atomic_bool stopping; /* processes_end was called, perhaps before processes_init */

/* Asked before each wait for a resource. A program that has ended still closes what it had open, and
 * that may wait. Only its own thread sets `ended`, so it needs no lock here. */
static bool must_stop_waiting(void)
{
    const Process *process = process_self();

    return (process && atomic_load(&process->ending) && !process->ended) ||
           handle_was_closed();
}

void processes_init(void)
{
    lock_init(&processes_lock);
    handles_init();
    locks_init();
    waits_set_stopped(must_stop_waiting);
    process_names_init();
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

/* Its children go on without a parent. */
static void remove_from_list(Process *process)
{
    Process **link = &processes;

    while (*link != process)
        link = &(*link)->next;
    *link = process->next;
    process->gone = true;
    for (Process *p = processes; p; p = p->next)
        if (p->parent == process->number)
            p->parent = 0;
}

/* The kernel (0), or a program that isn't ending. */
static bool parent_is_running(int parent)
{
    const Process *process = parent ? find(parent) : NULL;

    return !parent || (process && !atomic_load(&process->ending));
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

bool process_may_start(int parent)
{
    lock(&processes_lock);
    bool may = !atomic_load(&stopping) && parent_is_running(parent);
    unlock(&processes_lock);
    return may;
}

/* ---- The program's thread ---- */

static void free_process(Process *process)
{
    mem_free(process->path);
    mem_free(process->start);
    inherited_free(&process->inherited);
    mem_free(process);
}

void process_leave(Process *process)
{
    lock(&processes_lock);
    bool last = --process->users == 0;
    unlock(&processes_lock);
    if (last)
        free_process(process);
}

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
    process->code = NULL;

    lock(&processes_lock);
    process->ended = true; /* from here on, no other thread touches this thread */
    unlock(&processes_lock);

    process_names_end(process->number); /* before anybody hears that it has ended */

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
    process_locks_released(process, NULL);
    handles_close_all(process, end.reason != PROCESS_FINISHED);
    if (process->ended_event)
        process->ended_event(process->number, &end, process->arg);

    /* Only now, so that processes_end also waits for the event. */
    lock(&processes_lock);
    remove_from_list(process);
    unlock(&processes_lock);
    process_leave(process);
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
    if (atomic_load(&stopping) || !parent_is_running(process->parent)) {
        status = CODE_REFUSED;
    } else {
        process->number = new_number();
        process->thread = thread_create(process->name, run_process, process, PROGRAM_STACK_SIZE,
                                        process->priority);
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

static char *copy_text(const char *text)
{
    char *copy = mem_alloc(strlen(text) + 1);

    return copy ? strcpy(copy, text) : NULL;
}

/* Cut to fit, but not in the middle of a character: it is a text of a database. */
static void copy_name(char to[PROCESS_NAME_SIZE], const char *name)
{
    uint32_t character;

    snprintf(to, PROCESS_NAME_SIZE, "%s", name);
    size_t size = strlen(to);
    if (!name[size])
        return;
    size_t last = utf8_previous(to, size);
    utf8_decode(to + last, size - last, &character);
    if (character == UTF8_INVALID)
        to[last] = '\0';
}

CodeStatus process_load(const NewProcess *new, int *number)
{
    const char *only_name[] = { new->name, NULL };
    ProcessArguments given = new->arguments;

    if (!given.args)
        given.args = only_name;
    if (!given.folder)
        given.folder = "/";
    size_t start_size = start_memory_size(&given);
    if (start_size > ARGUMENTS_SIZE)
        return CODE_TOO_MANY_ARGS;

    Process *process = mem_alloc(sizeof *process);
    if (!process)
        return CODE_NO_MEMORY;
    *process = (Process){
        .parent = new->parent, .ends_with_parent = new->ends_with_parent,
        .path = copy_text(new->path), .ended_event = new->ended_event, .arg = new->arg,
        .start = mem_alloc(start_size), .start_size = start_size,
        .started = clock_now(), .users = 1, .priority = PRIORITY_PROGRAM_NORMAL
    };
    copy_name(process->name, new->name);

    CodeStatus status = CODE_NO_MEMORY;
    if (process->path && process->start && inherited_give(new->resources, process)) {
        start_memory_write(&given, 0, process->start);
        status = code_load(process->name, new->file, new->size, &process->code);
    }
    if (status == CODE_OK) {
        process->memory = code_memory(process->code) + PROGRAM_STACK_SIZE;
        status = launch(process, number); /* from here on, it may have ended and be gone */
        if (status == CODE_OK)
            return CODE_OK;
        code_unload(process->code);
    }
    handles_close_all(process, false); /* nothing closes: new->resources still has it all */
    free_process(process);
    return status;
}

CodeStatus process_start_file(const char *name, const void *file, size_t size,
                              const ProcessArguments *arguments, ProcessEndedEvent *ended_event,
                              void *arg, int *number)
{
    const NewProcess new = {
        .name = name, .path = "", .file = file, .size = size,
        .arguments = arguments ? *arguments : (ProcessArguments){ 0 },
        .ended_event = ended_event, .arg = arg,
    };

    return process_load(&new, number);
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
            .number = p->number, .parent = p->parent, .thread = p->thread,
            .ending = atomic_load(&p->ending)
        };
        memcpy(list[count].name, p->name, sizeof list[count].name - 1);
    }
    if (locked)
        unlock(&processes_lock);
    return count;
}

Process *process_use(int number)
{
    lock(&processes_lock);
    Process *process = find(number);
    if (process)
        process->users++;
    unlock(&processes_lock);
    return process;
}

Process *process_use_next(int number)
{
    Process *next = NULL;

    lock(&processes_lock);
    for (Process *p = processes; p; p = p->next)
        if (p->number > number && (!next || p->number < next->number))
            next = p;
    if (next)
        next->users++;
    unlock(&processes_lock);
    return next;
}

bool process_look(const Process *process, ProcessState *state, int *parent)
{
    lock(&processes_lock);
    bool here = !process->gone;
    *parent = process->parent;
    *state = process->ended || atomic_load(&process->ending) ? PROCESS_ENDING
             : all_paused ? PROCESS_PAUSED : PROCESS_RUNNING;
    unlock(&processes_lock);
    return here;
}

bool process_cpu_time(const Process *process, uint64_t *us)
{
    ThreadInfo info = { .cpu_us = CPU_TIME_UNKNOWN };

    lock(&processes_lock);
    bool here = !process->gone;
    if (here) /* its thread can't end while it is on the list */
        thread_info(process->thread, &info);
    unlock(&processes_lock);
    *us = info.cpu_us;
    return here;
}

/* ---- Settings ---- */

bool process_settings(const Process *process, ProcessSettings *settings)
{
    lock(&processes_lock);
    bool here = !process->gone;
    *settings = (ProcessSettings){ process->priority, process->memory_limit };
    unlock(&processes_lock);
    return here;
}

bool process_change_settings(Process *process, const ProcessSettings *change)
{
    lock(&processes_lock);
    bool here = !process->gone; /* its thread can't end while it is on the list */
    if (here && change->memory_limit >= 0)
        process->memory_limit = change->memory_limit;
    if (here && change->priority) {
        process->priority = change->priority;
        thread_set_priority(process->thread, change->priority);
    }
    unlock(&processes_lock);
    return here;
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

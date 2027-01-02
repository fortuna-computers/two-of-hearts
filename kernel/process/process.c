#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "jobs.h"
#include "kernel.h"
#include "libraries.h"
#include "locks.h"
#include "log.h"
#include "look.h"
#include "module.h"
#include "names.h"
#include "part.h"
#include "platform_limits.h"
#include "process_internal.h"
#include "resolver/waits.h"
#include "start-memory.h"
#include "utilities/utf8.h"

#define ANSWER_US 2000000 /* to answer "stop", before the end by force */
#define SLOW_STOP_US 10000000
#define MOST_LISTED 1000

/* Held while a program is paused or continued and its parent told, and when one ends: so the messages come
 * in the order of what happened, and "ended" is the last. Taken before the other locks of this module. */
static Lock pausing_lock;
Lock processes_lock; /* covers the list, the next two and part of each program */
static Process *processes;
static int last_number;
static bool all_paused;
static Thread *process_thread; /* NULL until processes_start_thread; with the lock */
static atomic_bool initialized;
static atomic_bool stopping; /* processes_end was called, perhaps before processes_init */

/* Asked before each wait for a resource. A program that has ended still closes what it had open, and
 * that may wait: its last thread is no longer in the program then. */
static bool must_stop_waiting(void)
{
    const Process *process = process_self();

    return (process && process_is_leaving(process)) || handle_was_closed();
}

void processes_init(void)
{
    lock_init(&pausing_lock);
    lock_init(&processes_lock);
    handles_init();
    locks_init();
    memory_more_init();
    waits_set_stopped(must_stop_waiting);
    waits_set_interrupted(process_interrupt_waits);
    signals_init();
    process_names_init();
    atomic_store(&initialized, true);
}

MODULE(processes_init);

/* ---- Ending. All with the lock held ---- */

/* The first one to ask decides what is reported. Once the program turns into another, only a stop from outside
 * ends the process: what the threads of the old one still do no longer counts. */
static bool begin_end(Process *process, ProcessEnd end)
{
    if (atomic_load(&process->ending) ||
        (end.reason != PROCESS_STOPPED && atomic_load(&process->next_program)))
        return false;
    process->end = end;
    atomic_store(&process->ending, true); /* before code_stop, which wakes the call */
    jobs_cancel_locked(process); /* the call waits for its copy to end */
    process_threads_do_locked(process, code_stop);
    return true;
}

static void stop_locked(Process *process)
{
    begin_end(process, (ProcessEnd){ .reason = PROCESS_STOPPED });
}

Process *process_find_locked(int number)
{
    Process *process = processes;

    while (process && process->number != number)
        process = process->next;
    return process;
}

/* Its children go on without a parent, but for those that must end with it and haven't been told yet. */
static void leave_children(int parent)
{
    for (Process *p = processes; p; p = p->next)
        if (p->parent == parent && (!p->ends_with_parent || p->end_at))
            p->parent = 0;
}

static void remove_from_list(Process *process)
{
    Process **link = &processes;

    while (*link != process)
        link = &(*link)->next;
    *link = process->next;
    process->gone = true;
    process->threads = NULL;
    leave_children(process->number); /* stop_children has told the others */
}

/* The kernel (0), or a program that neither is ending nor has ended, nor turns into another. */
static bool parent_is_running(int parent)
{
    const Process *process = parent ? process_find_locked(parent) : NULL;

    return !parent || (process && !process->ended && !process_is_leaving(process));
}

/* ---- For the calls ---- */

ProcessThread *process_thread_self(void)
{
    return code_context();
}

Process *process_self(void)
{
    const ProcessThread *self = process_thread_self();

    return self ? self->process : NULL;
}

void process_finish(Process *process, int result)
{
    lock(&processes_lock);
    begin_end(process, (ProcessEnd){ .reason = PROCESS_FINISHED, .result = result });
    unlock(&processes_lock);
}

/* With the lock held. */
static void add_thread_name(const ProcessThread *thread)
{
    char *crash = thread->process->crash;
    size_t length = strlen(crash);

    if (thread->number != 1)
        snprintf(crash + length, sizeof thread->process->crash - length, " (thread %s)", thread->name);
}

void process_crash(ProcessThread *thread, const char *format, ...)
{
    Process *process = thread->process;
    va_list args;

    va_start(args, format);
    lock(&processes_lock);
    if (begin_end(process, (ProcessEnd){ .reason = PROCESS_CRASHED })) {
        vsnprintf(process->crash, sizeof process->crash, format, args);
        add_thread_name(thread);
    }
    unlock(&processes_lock);
    va_end(args);
}

void process_fault(ProcessThread *thread, const CodeEnd *end)
{
    Process *process = thread->process;
    const ProcessEnd crashed = { .reason = PROCESS_CRASHED };

    lock(&processes_lock);
    bool counts = begin_end(process, crashed) ||
                  (process->end.reason == PROCESS_STOPPED && !atomic_load(&process->next_program));
    if (counts) {
        process->end = crashed;
        snprintf(process->crash, sizeof process->crash, "%s, in %s", end->what, end->where);
        add_thread_name(thread);
    }
    unlock(&processes_lock);
}

bool process_may_start(int parent)
{
    lock(&processes_lock);
    bool may = !atomic_load(&stopping) && parent_is_running(parent);
    unlock(&processes_lock);
    return may;
}

/* ---- "stop" ---- */

Error process_ask_stop(int number, bool *keep)
{
    lock(&processes_lock);
    Process *process = process_find_locked(number);
    *keep = process && process->answers_stop;
    if (process && !*keep && !process->ended)
        stop_locked(process);
    unlock(&processes_lock);
    return process ? OK : ERROR_GONE;
}

void process_answers_stop(Process *process)
{
    lock(&processes_lock);
    process->answers_stop = true;
    unlock(&processes_lock);
}

bool process_reads_signals(Process *process)
{
    lock(&processes_lock);
    bool reads = process->answers_stop;
    unlock(&processes_lock);
    return reads;
}

/* ---- The function that runs on signals ---- */

Error process_set_on_signal(Process *process, void (*function)(void))
{
    lock(&processes_lock);
    bool may = !function || process->answers_stop;
    unlock(&processes_lock);
    Error e = may ? code_set_interrupt(function) : ERROR_BAD_REQUEST;
    if (e != OK)
        return e;
    lock(&processes_lock);
    process->interrupts = function != NULL;
    unlock(&processes_lock);
    /* Those that came before. A later one interrupts by itself. */
    if (function && !signals_is_empty(process))
        code_interrupt(thread_self());
    return OK;
}

void process_interrupt(int number, bool is_stop)
{
    lock(&processes_lock);
    Process *process = process_find_locked(number);
    /* False from code_interrupt: the function is running, and a copy that it makes itself goes on. The main
     * thread may have left before the others. */
    if (process && process->interrupts && !process->ended && process->main.thread &&
        code_interrupt(process->main.thread) && is_stop)
        jobs_interrupt_locked(process);
    unlock(&processes_lock);
}

bool process_interrupt_waits(void)
{
    return process_self() && code_interrupt_waits();
}

/* ---- The end of those that don't answer ---- */

static void wake_process_thread(void)
{
    if (process_thread)
        thread_wake(process_thread);
}

/* A child that must end with this parent and hasn't been told, or 0. From now on it has 2 seconds. */
static int next_to_stop(int parent)
{
    int number = 0;

    lock(&processes_lock);
    for (Process *p = processes; p && !number; p = p->next)
        if (p->parent == parent && p->ends_with_parent && !p->end_at) {
            p->end_at = time_now_us() + ANSWER_US;
            number = p->number;
            wake_process_thread();
        }
    unlock(&processes_lock);
    return number;
}

/* The parent has ended, so it gets no more children. */
static void stop_children(int parent)
{
    int child;

    while ((child = next_to_stop(parent)))
        process_tell(child, "stop");
}

/* Ends those whose time is over, and returns how long until the next one, in ms. With the lock held. */
static uint32_t end_late(void)
{
    uint64_t now = time_now_us(), next = UINT64_MAX;

    for (Process *p = processes; p; p = p->next) {
        if (!p->end_at || p->ended || atomic_load(&p->ending))
            continue;
        if (p->end_at <= now)
            stop_locked(p);
        else if (p->end_at < next)
            next = p->end_at;
    }
    return next == UINT64_MAX ? FOREVER : (uint32_t)((next - now + 999) / 1000);
}

/* Those that asked it for themselves: code_pause can't be called by a thread that it pauses. With the lock
 * held. */
static void pause_waiting(void)
{
    for (Process *p = processes; p; p = p->next) {
        if (p->pauses_itself && !p->ended)
            process_threads_do_locked(p, code_pause);
        p->pauses_itself = false;
    }
}

static void run_process_thread(void *arg)
{
    (void)arg;
    for (;;) {
        lock(&processes_lock);
        pause_waiting();
        uint32_t ms = end_late();
        unlock(&processes_lock);
        thread_sleep(ms);
    }
}

void processes_start_thread(void)
{
    lock(&processes_lock);
    process_thread = thread_create("process", run_process_thread, NULL, PROCESS_STACK_SIZE, PRIORITY_NORMAL);
    if (!process_thread)
        kernel_crash("no memory for the thread process");
    unlock(&processes_lock);
}

/* ---- The end of a program ---- */

static void free_process(Process *process)
{
    mem_free(process->path);
    mem_free(process->libraries);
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

int process_number(const Process *process)
{
    return process->number;
}

void process_over(Process *process)
{
    code_unload(process->code);
    process->code = NULL;
    process_memory_free(process);

    lock(&pausing_lock);
    lock(&processes_lock);
    process->ended = true; /* from here on, no other thread touches this thread */
    int parent = process->parent;
    unlock(&processes_lock);
    unlock(&pausing_lock);

    process_names_end(process->number); /* before anybody hears that it has ended */

    const ProcessEnd end = process->end; /* nobody changes it any more */
    if (end.reason == PROCESS_CRASHED)
        log_error("program", "%s (%d) crashed: %s", process->name, process->number, process->crash);
    handles_close_all(process, end.reason != PROCESS_FINISHED);
    owned_folder_end(&process->shared, true); /* after the close, which ends its pipes */
    signals_tell_end(parent, process->number, &end);
    stop_children(process->number);
    signals_end(process);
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
    while (process_find_locked(last_number));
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
        process->main.thread = thread_create(process->name, process_thread_run, &process->main,
                                             PROGRAM_STACK_SIZE, process->priority);
        if (process->main.thread) {
            process->next = processes;
            processes = process;
            *number = process->number;
            if (all_paused) /* before it can run: it waits for the lock */
                code_pause(process->main.thread);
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

/* One that never ran. */
static void discard(Process *process)
{
    if (process->code)
        code_unload(process->code);
    process->code = NULL;
    handles_close_all(process, false); /* nothing closes: the HeldResources still have it all */
    free_process(process);
}

/* With its libraries. */
static CodeStatus load_code(const NewProcess *new, Process *process)
{
    Libraries *libraries;
    CodeStatus status = libraries_gather(process->name, new->file, new->size, new->parent, &libraries);

    if (status != CODE_OK)
        return status;
    status = code_load(libraries->files, libraries->count, &process->code);
    process->libraries = libraries->paths;
    libraries->paths = NULL;
    libraries_free(libraries);
    return status;
}

/* All but its number and its thread. */
static CodeStatus create(const NewProcess *new, Process **created)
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
    process->main = (ProcessThread){ .process = process, .number = 1, .started = process->started };
    memcpy(process->main.name, process->name, sizeof process->name);
    process->threads = &process->main;
    process->last_thread = 1;

    CodeStatus status = CODE_NO_MEMORY;
    if (process->path && process->start && inherited_give(new->resources, process)) {
        start_memory_write(&given, 0, process->start);
        status = load_code(new, process);
    }
    if (status != CODE_OK) {
        discard(process);
        return status;
    }
    process->memory = code_memory(process->code) + PROGRAM_STACK_SIZE;
    *created = process;
    return CODE_OK;
}

CodeStatus process_load(const NewProcess *new, int *number)
{
    Process *process;
    CodeStatus status = create(new, &process);

    if (status != CODE_OK)
        return status;
    status = launch(process, number); /* from here on, it may have ended and be gone */
    if (status != CODE_OK)
        discard(process);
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

/* ---- Turning into another program ---- */

CodeStatus process_load_next(Process *process, const NewProcess *new)
{
    Process *next;
    CodeStatus status = create(new, &next);

    if (status != CODE_OK)
        return status;
    lock(&processes_lock);
    bool may = !atomic_load(&stopping) && parent_is_running(process->number);
    if (may) {
        atomic_store(&process->next_program, next); /* before code_stop, as in begin_end */
        jobs_cancel_locked(process);
        process_threads_do_locked(process, code_stop);
    }
    unlock(&processes_lock);
    if (!may)
        discard(next);
    return may ? CODE_OK : CODE_REFUSED;
}

static void wait_other_threads(const Process *process)
{
    uint32_t ms = 1;

    for (;;) {
        lock(&processes_lock);
        bool alone = !process->main.next; /* the first of the list */
        unlock(&processes_lock);
        if (alone)
            return;
        ms = thread_sleep(ms) ? 1 : ms < 100 ? ms * 2 : ms;
    }
}

/* What the old program had goes away, as at its end. The number, the names, the settings, the children and
 * the signals are of the process, and so is `shared`. */
static void drop_program(Process *process)
{
    code_unload(process->code);
    process->code = NULL;
    process_memory_free(process);
    handles_close_all(process, false);
}

/* next keeps what must be freed of the old one. */
static void take_program(Process *process, Process *next)
{
    char *old_path = process->path, *old_libraries = process->libraries;
    InheritedList old_inherited = process->inherited;

    handles_move(process, next);
    lock(&processes_lock);
    memcpy(process->name, next->name, sizeof process->name);
    memcpy(process->main.name, next->name, sizeof process->main.name);
    process->path = next->path;
    process->libraries = next->libraries;
    process->inherited = next->inherited;
    process->start = next->start;
    process->start_size = next->start_size;
    process->code = next->code;
    process->memory = next->memory;
    process->answers_stop = process->interrupts = false;
    atomic_store(&process->next_program, NULL);
    /* The stop of an end that came meanwhile was perhaps the one that took this thread out of the old program. */
    if (atomic_load(&process->ending))
        code_stop(process->main.thread);
    unlock(&processes_lock);
    next->path = old_path;
    next->libraries = old_libraries;
    next->inherited = old_inherited;
    next->start = NULL;
    next->code = NULL;
}

bool process_goes_on(Process *process)
{
    Process *next = atomic_load(&process->next_program);
    bool keep;

    if (!next) /* if it isn't ending either, the stop was for the last program, and came after it had left */
        return !atomic_load(&process->ending);
    wait_other_threads(process);
    drop_program(process);
    take_program(process, next);
    free_process(next);
    if (signals_has_stop(process)) /* the new program doesn't answer it */
        process_ask_stop(process->number, &keep);
    return true;
}

/* ---- Modules ---- */

Error process_add_module(const char *name, int *number)
{
    if (!atomic_load(&initialized))
        return ERROR_NOT_SUPPORTED;
    Process *process = mem_alloc(sizeof *process);
    char *path = copy_text("");
    if (!process || !path) {
        mem_free(process);
        mem_free(path);
        return ERROR_NO_MEMORY;
    }
    *process = (Process){ .path = path, .module = true, .answers_stop = true, .started = clock_now(),
                          .users = 1 };
    copy_name(process->name, name);
    lock(&processes_lock);
    process->number = *number = new_number();
    process->next = processes;
    processes = process;
    unlock(&processes_lock);
    return OK;
}

void process_forget_all(int number)
{
    Process *process = process_use(number);

    if (!process)
        return;
    if (process->module) {
        process_locks_released(process, NULL);
        lock(&processes_lock);
        jobs_cancel_locked(process);
        unlock(&processes_lock);
        handles_abandon_all(process);
        owned_folder_end(&process->shared, false);
        stop_children(number);
        lock(&processes_lock);
        leave_children(number);
        unlock(&processes_lock);
        signals_empty(process); /* last, since closing may have said something */
    }
    process_leave(process);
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
            process_threads_do_locked(process, code_pause);
    unlock(&processes_lock);
}

void processes_resume(void)
{
    lock(&processes_lock);
    all_paused = false;
    for (Process *process = processes; process; process = process->next)
        if (!process->ended && !process->paused)
            process_threads_do_locked(process, code_resume);
    unlock(&processes_lock);
}

bool process_is_paused_locked(const Process *process)
{
    return (all_paused && !process->module) || process->paused;
}

bool process_has_pause(const Process *process)
{
    lock(&processes_lock);
    bool has = !process->gone && process->paused;
    unlock(&processes_lock);
    return has;
}

/* With both locks held. */
static Error change_pause(Process *process, bool pause)
{
    if (process->module)
        return ERROR_NOT_SUPPORTED;
    if (process->ended || atomic_load(&process->ending))
        return ERROR_GONE;
    if (process->paused == pause)
        return pause ? ERROR_FILE_EXISTS : ERROR_NOT_FOUND;
    process->paused = pause;
    process->pauses_itself = pause && process == process_self();
    if (process->pauses_itself)
        wake_process_thread();
    else if (pause)
        process_threads_do_locked(process, code_pause);
    else if (!all_paused)
        process_threads_do_locked(process, code_resume);
    return OK;
}

/* A thread of the program itself waits in its call until the pause is set, and then stops as the call ends. Before
 * processes_start_thread nobody sets it, so it goes on until then. */
static bool waits_for_own_pause(const Process *process)
{
    lock(&processes_lock);
    bool waits = process_thread && process->pauses_itself && process == process_self();
    unlock(&processes_lock);
    return waits;
}

Error process_change_pause(Process *process, bool pause)
{
    char message[SIGNAL_SIZE];

    lock(&pausing_lock);
    lock(&processes_lock);
    Error e = change_pause(process, pause);
    int parent = process->parent;
    bool reads_signals = process->answers_stop;
    unlock(&processes_lock);
    if (e == OK && !pause && reads_signals)
        process_tell(process->number, "continue");
    if (e == OK && parent) {
        snprintf(message, sizeof message, "%s %d", pause ? "paused" : "continued", process->number);
        process_tell(parent, message);
    }
    unlock(&pausing_lock);
    while (waits_for_own_pause(process))
        thread_sleep(1);
    return e;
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
            .number = p->number, .parent = p->parent, .thread = p->main.thread,
            .cpu_us = process_cpu_time_locked(p), .ending = atomic_load(&p->ending), .module = p->module
        };
        memcpy(list[count].name, p->name, sizeof list[count].name - 1);
    }
    if (locked)
        unlock(&processes_lock);
    return count;
}

LookResult process_use_to_look(int number, Process **process)
{
    LookWalk walk = { .left = MOST_LISTED };

    if (!atomic_load(&initialized))
        return LOOK_NONE;
    bool locked = look_lock(&processes_lock);
    Process *p = processes;
    while (look_at(&walk, p, sizeof *p) && p->number != number)
        p = p->next;
    LookResult result = walk.damaged ? LOOK_DAMAGED : p ? LOOK_OK : LOOK_NONE;
    if (result == LOOK_OK && locked)
        p->users++;
    look_unlock(&processes_lock, locked);
    *process = p;
    return result;
}

void process_leave_looked(Process *process)
{
    if (!part_after_crash())
        process_leave(process);
}

void process_look_details(const Process *process, bool *paused, size_t *memory)
{
    bool locked = look_lock(&processes_lock);

    *paused = process->paused;
    *memory = process->memory;
    look_unlock(&processes_lock, locked);
}

Process *process_use(int number)
{
    lock(&processes_lock);
    Process *process = process_find_locked(number);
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

void process_name(const Process *process, char name[PROCESS_NAME_SIZE])
{
    lock(&processes_lock);
    memcpy(name, process->name, PROCESS_NAME_SIZE);
    unlock(&processes_lock);
}

bool process_own_name(char *name, size_t size)
{
    const Process *process = process_self();

    if (!process)
        return false;
    lock(&processes_lock);
    snprintf(name, size, "%s", process->name);
    unlock(&processes_lock);
    return true;
}

int process_current(void)
{
    const Process *process = process_self();

    return process ? process->number : 0;
}

Error process_give_path(const Process *process, DbValue *value)
{
    lock(&processes_lock);
    Error e = db_value_set_text(value, process->path);
    unlock(&processes_lock);
    return e;
}

size_t process_library_count(const Process *process)
{
    size_t count = 0;

    lock(&processes_lock);
    while (libraries_path(process->libraries, count))
        count++;
    unlock(&processes_lock);
    return count;
}

Error process_give_library(const Process *process, size_t index, DbValue *value)
{
    lock(&processes_lock);
    const char *path = libraries_path(process->libraries, index);
    Error e = path ? db_value_set_text(value, path) : ERROR_NOT_FOUND;
    unlock(&processes_lock);
    return e;
}

bool process_look(const Process *process, ProcessState *state, int *parent)
{
    lock(&processes_lock);
    bool here = !process->gone;
    *parent = process->parent;
    *state = process->ended || atomic_load(&process->ending) ? PROCESS_ENDING
             : process_is_paused_locked(process) ? PROCESS_PAUSED : PROCESS_RUNNING;
    unlock(&processes_lock);
    return here;
}

bool process_cpu_time(const Process *process, uint64_t *us)
{
    lock(&processes_lock);
    bool here = !process->gone;
    *us = process_cpu_time_locked(process);
    unlock(&processes_lock);
    return here;
}

Error process_open_shared(Process *process, const char *inside, unsigned how, Resource **resource)
{
    lock(&processes_lock);
    Error e = owned_folder_open_locked(&process->shared, atomic_load(&process->ending), inside, how, resource);
    unlock(&processes_lock);
    return e;
}

size_t process_memory(const Process *process)
{
    lock(&processes_lock);
    size_t memory = process->memory;
    unlock(&processes_lock);
    return memory;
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
    bool here = !process->gone;
    if (here && change->memory_limit >= 0)
        process->memory_limit = change->memory_limit;
    if (here && change->priority) {
        process->priority = change->priority;
        for (const ProcessThread *t = process->threads; t; t = t->next)
            thread_set_priority(t->thread, change->priority);
    }
    unlock(&processes_lock);
    return here;
}

/* ---- Its memory ---- */

bool process_count_memory_locked(Process *process, size_t size)
{
    if (process->memory_limit &&
        (int64_t)process->memory + (int64_t)size > process->memory_limit)
        return false;
    process->memory += size;
    return true;
}

bool process_count_memory(Process *process, size_t size)
{
    lock(&processes_lock);
    bool may = process_count_memory_locked(process, size);
    unlock(&processes_lock);
    return may;
}

void process_uncount_memory(Process *process, size_t size)
{
    lock(&processes_lock);
    process->memory -= size;
    unlock(&processes_lock);
}

/* ---- Stopping ---- */

Error process_end(int number)
{
    Error e = OK;

    lock(&processes_lock);
    Process *process = process_find_locked(number);
    if (!process || process->ended)
        e = ERROR_GONE;
    else if (process->module)
        e = ERROR_NOT_SUPPORTED;
    else
        stop_locked(process);
    unlock(&processes_lock);
    return e;
}

/* The newest one that isn't a module, or NULL. With the lock held. */
static const Process *any_program(void)
{
    const Process *process = processes;

    while (process && process->module)
        process = process->next;
    return process;
}

/* With the lock held; without it while it sleeps. */
static void wait_none(uint64_t limit_us)
{
    uint64_t start = time_now_us();

    while (any_program() && time_now_us() - start < limit_us) {
        unlock(&processes_lock);
        thread_sleep(1);
        lock(&processes_lock);
    }
}

/* Also from a pause of kshell, or they couldn't answer "stop": only those that answer are still there. */
static void continue_all(void)
{
    lock(&processes_lock);
    for (Process *process = processes; process; process = process->next)
        process->paused = process->pauses_itself = false;
    unlock(&processes_lock);
    processes_resume();
}

static void ask_all_to_stop(void)
{
    Process *process;

    for (int number = 0; (process = process_use_next(number)); process_leave(process)) {
        number = process->number;
        if (!process->module)
            process_tell(number, "stop");
    }
}

/* Refuses new programs, and in the same moment ends those that don't answer "stop": one that found itself
 * refused before it was stopped could return by itself, as if it had finished. */
static void refuse_and_stop(void)
{
    lock(&processes_lock);
    atomic_store(&stopping, true);
    for (Process *process = processes; process; process = process->next)
        if (!process->ended && !process->module && !process->answers_stop)
            stop_locked(process);
    unlock(&processes_lock);
}

bool processes_are_ending(void)
{
    return atomic_load(&stopping);
}

void processes_end(void)
{
    if (!atomic_load(&initialized)) {
        atomic_store(&stopping, true);
        /* In this order: processes_init may be running now. */
        if (!atomic_load(&initialized))
            return;
    }

    refuse_and_stop();
    ask_all_to_stop();
    continue_all();

    lock(&processes_lock);
    wait_none(ANSWER_US);
    for (Process *process = processes; process; process = process->next)
        if (!process->ended && !process->module)
            stop_locked(process);
    wait_none(SLOW_STOP_US);
    const Process *late = any_program();
    if (late)
        log_error("program", "%s (%d) doesn't end", late->name, late->number);
    wait_none(UINT64_MAX);
    unlock(&processes_lock);
}

/* The threads of a program: starting them, what they do at their end, and looking at them. The last one to
 * leave the program ends it (process_over in process.c). */
#include <limits.h>
#include <string.h>

#include "clock.h"
#include "locks.h"
#include "look.h"
#include "part.h"
#include "platform_limits.h"
#include "process_internal.h"
#include "resolver/waits.h"
#include "start-memory.h"

/* ---- The function of each one ---- */

static void write_start(void *context, void *to)
{
    Process *process = ((ProcessThread *)context)->process;

    start_memory_write(&(ProcessArguments){ .args = (const char **)process->start->args,
                                            .env = (const char **)process->start->env,
                                            .folder = process->start->folder },
                       process->number, to);
    mem_free(process->start);
    process->start = NULL;
}

/* A thread that only returns, unless it is the main one, doesn't end the program. */
static void end_program(ProcessThread *thread, const CodeEnd *how)
{
    if (how->reason == CODE_CRASHED)
        process_fault(thread, how);
    else if (how->reason == CODE_FINISHED && thread->number == 1)
        process_finish(thread->process, how->result);
}

/* The memory of the stack goes away with this thread, unless the program gave it, and a call of another one
 * may still write there, such as a read into a variable of a function that has returned. */
static void wait_for_stack(const Process *process)
{
    uint32_t ms = 1;

    while (memory_stack_is_held(process))
        ms = thread_sleep(ms) ? 1 : ms < 100 ? ms * 2 : ms;
}

/* False if it is the last one: then it stays on the list until the program is over. */
static bool leave(ProcessThread *thread)
{
    Process *process = thread->process;
    ThreadInfo info;

    lock(&processes_lock);
    bool others = process->threads != thread || thread->next;
    if (others) {
        ProcessThread **link = &process->threads;

        while (*link != thread)
            link = &(*link)->next;
        *link = thread->next;
        process->memory -= thread->memory;
        if (thread_info(thread->thread, &info) && info.cpu_us != CPU_TIME_UNKNOWN)
            process->cpu_us += info.cpu_us;
        thread->thread = NULL;
    }
    unlock(&processes_lock);
    return others;
}

/* Until it is over for this thread, which then has nothing more of it. */
static void run_program(ProcessThread *thread)
{
    Process *process = thread->process;
    CodeEnd how;
    const CodeRun run = {
        .handler = call_handle,
        .context = thread,
        .start_size = process->start_size,
        .write_start = write_start,
        .run = thread->run,
        .data = thread->data,
    };

    /* The main thread comes here again with its next program. */
    lock(&processes_lock);
    thread->shared.ended = false;
    unlock(&processes_lock);
    code_run(process->code, &run, &how);
    end_program(thread, &how); /* first, so that no other thread goes on with what this one had locked */
    process_locks_released(process, thread_self());
    /* Before the wait: a call that uses the stack may be waiting for something in there. */
    owned_folder_end(&thread->shared, true);
    wait_for_stack(process);
}

void process_thread_run(void *arg)
{
    ProcessThread *thread = arg;
    Process *process = thread->process;
    bool is_main = thread->number == 1; /* and part of process, which may go away */

    /* Whoever starts it holds it until it is on the list, and then it may have to wait for a pause. */
    lock(&processes_lock);
    unlock(&processes_lock);

    do
        run_program(thread);
    while (is_main && process_goes_on(process));
    if (!leave(thread))
        process_over(process);
    if (!is_main)
        mem_free(thread);
}

/* ---- Starting ---- */

/* With the lock held, for which the new thread waits. */
static Error launch(ProcessThread *thread, void *memory, size_t stack)
{
    Process *process = thread->process;
    ProcessThread **last = &process->threads;

    if (process_is_leaving(process))
        return ERROR_STOPPED;
    if (process->last_thread == INT_MAX || !process_count_memory_locked(process, thread->memory))
        return ERROR_NO_MEMORY;
    thread->number = process->last_thread + 1;
    thread->thread = code_thread_create(process->code, thread->name, process_thread_run, thread, memory,
                                        stack, process->priority);
    if (!thread->thread) {
        process->memory -= thread->memory;
        return ERROR_NO_MEMORY;
    }
    process->last_thread++;
    while (*last)
        last = &(*last)->next;
    *last = thread;
    if (process_is_paused_locked(process))
        code_pause(thread->thread);
    return OK;
}

Error process_thread_start(Process *process, const NewThread *new, int *number)
{
    ProcessThread *thread = mem_alloc(sizeof *thread);

    if (!thread)
        return ERROR_NO_MEMORY;
    *thread = (ProcessThread){ .process = process, .started = clock_now(), .run = new->run,
                               .data = new->data, .memory = THREAD_KERNEL_STACK_SIZE };
    if (!new->memory) /* otherwise it counts already */
        thread->memory += new->stack;
    strncpy(thread->name, new->name, sizeof thread->name - 1);
    lock(&processes_lock);
    Error e = launch(thread, new->memory, new->stack);
    if (e == OK && number)
        *number = thread->number;
    unlock(&processes_lock);
    if (e != OK) /* otherwise it may have ended already */
        mem_free(thread);
    return e;
}

/* ---- All of them ---- */

void process_threads_do_locked(const Process *process, void (*action)(Thread *))
{
    for (const ProcessThread *t = process->threads; t; t = t->next)
        action(t->thread);
}

/* Also after a crash, which may have damaged the list. */
static bool can_look(const ProcessThread *thread)
{
    return thread && mem_accessible(thread, sizeof *thread, false);
}

uint64_t process_cpu_time_locked(const Process *process)
{
    uint64_t sum = process->cpu_us;

    if (process->module)
        return CPU_TIME_UNKNOWN;
    for (const ProcessThread *t = process->threads; can_look(t); t = t->next) {
        ThreadInfo info = { .cpu_us = CPU_TIME_UNKNOWN };

        thread_info(t->thread, &info);
        if (info.cpu_us == CPU_TIME_UNKNOWN)
            return CPU_TIME_UNKNOWN;
        sum += info.cpu_us;
    }
    return sum;
}

/* ---- Looking ---- */

size_t process_threads_list(int number, ProcessThreadInfo *list, size_t size)
{
    bool locked = !part_after_crash();
    size_t count = 0;

    if (locked)
        lock(&processes_lock);
    const Process *process = process_find_locked(number);
    for (const ProcessThread *t = process ? process->threads : NULL; can_look(t); t = t->next, count++) {
        if (count >= size)
            continue;
        list[count] = (ProcessThreadInfo){ .number = t->number, .thread = t->thread };
        memcpy(list[count].name, t->name, sizeof list[count].name - 1);
    }
    if (locked)
        unlock(&processes_lock);
    return count;
}

int process_thread_next(const Process *process, int number, int64_t *started)
{
    lock(&processes_lock);
    const ProcessThread *t = process->threads;
    while (t && t->number <= number)
        t = t->next;
    int next = t ? t->number : 0;
    if (t)
        *started = t->started;
    unlock(&processes_lock);
    return next;
}

Error process_thread_open_shared(Process *process, int number, const char *inside, unsigned how,
                                 Resource **resource)
{
    lock(&processes_lock);
    ProcessThread *t = process->threads;
    while (t && t->number != number)
        t = t->next;
    Error e = t ? owned_folder_open_locked(&t->shared, atomic_load(&process->ending), inside, how, resource)
                : ERROR_FILE_NOT_FOUND;
    unlock(&processes_lock);
    return e;
}

void process_thread_sleeps(ProcessThread *thread, bool sleeps)
{
    if (sleeps) {
        lock(&processes_lock);
        thread->sleeping_since = time_now_us();
        unlock(&processes_lock);
    }
    atomic_store(&thread->sleeping, sleeps);
}

LookResult process_thread_moment(const Process *process, int number, ThreadMoment *moment)
{
    LookWalk walk = { .left = LOOK_MOST };
    ThreadInfo info;
    bool locked = look_lock(&processes_lock);

    const ProcessThread *t = process->threads;
    while (look_at(&walk, t, sizeof *t) && t->number != number)
        t = t->next;
    LookResult result = walk.damaged ? LOOK_DAMAGED : t ? LOOK_OK : LOOK_NONE;
    if (result == LOOK_OK) {
        *moment = (ThreadMoment){ .thread = t->thread, .sleeping = atomic_load(&t->sleeping),
                                  .sleeping_since = t->sleeping_since,
                                  .wants_lock = atomic_load(&t->wants_lock) };
        /* It can't end while it is on the list, but after a crash the address may be wrong. */
        moment->has_position = (locked || thread_info(t->thread, &info)) &&
                               thread_position(t->thread, &moment->position);
    }
    look_unlock(&processes_lock, locked);
    return result;
}

LookResult process_thread_find(const Process *process, const Thread *thread, int *number)
{
    LookWalk walk = { .left = LOOK_MOST };
    bool locked = look_lock(&processes_lock);

    const ProcessThread *t = process->threads;
    while (look_at(&walk, t, sizeof *t) && t->thread != thread)
        t = t->next;
    LookResult result = walk.damaged ? LOOK_DAMAGED : t ? LOOK_OK : LOOK_NONE;
    if (result == LOOK_OK)
        *number = t->number;
    look_unlock(&processes_lock, locked);
    return result;
}

bool process_thread_look(Process *process, int number, ThreadLook *look)
{
    ThreadInfo info = { .cpu_us = CPU_TIME_UNKNOWN };
    const Thread *thread = NULL;
    bool sleeping = false, paused = false;

    lock(&processes_lock);
    const ProcessThread *t = process->threads;
    while (t && t->number != number)
        t = t->next;
    if (t) {
        thread = t->thread;
        thread_info(thread, &info); /* it can't end while it is on the list */
        *look = (ThreadLook){ .started = t->started, .cpu_us = info.cpu_us, .stack = info.stack,
                              .stack_used = info.stack_used };
        memcpy(look->name, t->name, sizeof look->name);
        sleeping = atomic_load(&t->sleeping);
        paused = process_is_paused_locked(process);
    }
    unlock(&processes_lock);
    if (!thread)
        return false;
    /* From here on it is only compared, since it may end. */
    if (sleeping || waits_has(thread)) {
        look->state = THREAD_WAITING;
        look->waits_for = handle_used_by(process, thread);
    }
    if (paused)
        look->state = THREAD_PAUSED;
    return true;
}

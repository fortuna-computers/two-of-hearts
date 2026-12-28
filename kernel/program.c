#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "module.h"
#include "part.h"
#include "program_internal.h"

#define PROGRAM_STACK (64 * 1024)
#define SLOW_STOP_US 10000000
#define MOST_LISTED 1000

static Lock programs_lock; /* covers the list, the next two and part of each program */
static Program *programs;
static int last_number;
static bool all_paused;
static atomic_bool initialized;
static atomic_bool stopping; /* programs_stop was called, perhaps before programs_init */

void programs_init(void)
{
    lock_init(&programs_lock);
    atomic_store(&initialized, true);
}

MODULE(programs_init);

/* ---- Ending. All with the lock held ---- */

/* The first one to ask decides what is reported. */
static bool begin_end(Program *program, ProgramEnd end)
{
    if (atomic_load(&program->ending))
        return false;
    program->end = end;
    atomic_store(&program->ending, true); /* before code_stop, which wakes the call */
    code_stop(program->thread);
    return true;
}

static void stop_locked(Program *program)
{
    begin_end(program, (ProgramEnd){ .reason = PROGRAM_STOPPED });
}

static Program *find(int number)
{
    Program *program = programs;

    while (program && program->number != number)
        program = program->next;
    return program;
}

static void remove_from_list(Program *program)
{
    Program **link = &programs;

    while (*link != program)
        link = &(*link)->next;
    *link = program->next;
}

/* ---- For the calls ---- */

void program_finish(Program *program, int result)
{
    lock(&programs_lock);
    begin_end(program, (ProgramEnd){ .reason = PROGRAM_FINISHED, .result = result });
    unlock(&programs_lock);
}

void program_crash(Program *program, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    lock(&programs_lock);
    if (begin_end(program, (ProgramEnd){ .reason = PROGRAM_CRASHED }))
        vsnprintf(program->crash, sizeof program->crash, format, args);
    unlock(&programs_lock);
    va_end(args);
}

/* ---- The program's thread ---- */

static void run_program(void *arg)
{
    Program *program = arg;
    CodeEnd how;

    /* program_start holds it until the program is on the list, with its thread. */
    lock(&programs_lock);
    unlock(&programs_lock);

    code_run(program->code, call_handle, program, &how);
    code_unload(program->code);

    lock(&programs_lock);
    program->ended = true; /* from here on, no other thread touches this thread */
    unlock(&programs_lock);

    ProgramEnd end = { 0 };
    switch (how.reason) {
    case CODE_FINISHED:
        end = (ProgramEnd){ .reason = PROGRAM_FINISHED, .result = how.result };
        break;
    case CODE_CRASHED:
        end.reason = PROGRAM_CRASHED;
        log_error("program", "%s (%d) crashed: %s, in %s", program->name, program->number,
                  how.what, how.where);
        break;
    case CODE_STOPPED:
        end = program->end;
        if (end.reason == PROGRAM_CRASHED)
            log_error("program", "%s (%d) crashed: %s", program->name, program->number,
                      program->crash);
        break;
    }
    program->ended_event(program->number, &end, program->arg);

    /* Only now, so that programs_stop also waits for the event. */
    lock(&programs_lock);
    remove_from_list(program);
    unlock(&programs_lock);
    mem_free(program);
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
static CodeStatus launch(Program *program, int *number)
{
    CodeStatus status = CODE_OK;

    lock(&programs_lock);
    if (atomic_load(&stopping)) {
        status = CODE_REFUSED;
    } else {
        program->number = new_number();
        program->thread = thread_create(program->name, run_program, program, PROGRAM_STACK,
                                        PRIORITY_NORMAL);
        if (program->thread) {
            program->next = programs;
            programs = program;
            *number = program->number;
            if (all_paused) /* before it can run: it waits for the lock */
                code_pause(program->thread);
        } else {
            status = CODE_NO_MEMORY;
        }
    }
    unlock(&programs_lock);
    return status;
}

CodeStatus program_start(const char *name, const void *file, size_t size,
                         ProgramEndedEvent *ended_event, void *arg, int *number)
{
    Program *program = mem_alloc(sizeof *program);

    if (!program)
        return CODE_NO_MEMORY;
    *program = (Program){ .ended_event = ended_event, .arg = arg };
    snprintf(program->name, sizeof program->name, "%s", name);

    CodeStatus status = code_load(name, file, size, &program->code);
    if (status == CODE_OK) {
        status = launch(program, number); /* from here on, it may have ended and be gone */
        if (status == CODE_OK)
            return CODE_OK;
        code_unload(program->code);
    }
    mem_free(program);
    return status;
}

/* ---- Pausing ---- */

/* code_pause waits with the lock held, but never for a program that wants the lock: one that is
 * in a call counts as paused. */
void programs_pause(void)
{
    lock(&programs_lock);
    all_paused = true;
    for (Program *program = programs; program; program = program->next)
        if (!program->ended)
            code_pause(program->thread);
    unlock(&programs_lock);
}

void programs_resume(void)
{
    lock(&programs_lock);
    all_paused = false;
    for (Program *program = programs; program; program = program->next)
        if (!program->ended)
            code_resume(program->thread);
    unlock(&programs_lock);
}

/* ---- Looking ---- */

size_t programs_list(ProgramInfo *list, size_t size)
{
    size_t count = 0;

    if (!atomic_load(&initialized))
        return 0;
    bool locked = !part_after_crash(); /* then whoever holds it may never run again */
    if (locked)
        lock(&programs_lock);
    for (const Program *p = programs;
         p && count < MOST_LISTED && mem_accessible(p, sizeof *p, false); p = p->next, count++) {
        if (count >= size)
            continue;
        list[count] = (ProgramInfo){
            .number = p->number, .thread = p->thread, .ending = atomic_load(&p->ending)
        };
        memcpy(list[count].name, p->name, sizeof list[count].name - 1);
    }
    if (locked)
        unlock(&programs_lock);
    return count;
}

/* ---- Stopping ---- */

bool program_stop(int number)
{
    lock(&programs_lock);
    Program *program = find(number);
    bool found = program && !program->ended;
    if (found)
        stop_locked(program);
    unlock(&programs_lock);
    return found;
}

void programs_stop(void)
{
    uint64_t start = time_now_us();
    bool logged = false;

    /* In this order: programs_init may be running now. */
    atomic_store(&stopping, true);
    if (!atomic_load(&initialized))
        return;

    lock(&programs_lock);
    for (Program *program = programs; program; program = program->next)
        if (!program->ended)
            stop_locked(program);
    while (programs) {
        if (!logged && time_now_us() - start > SLOW_STOP_US) {
            log_error("program", "%s (%d) doesn't end", programs->name, programs->number);
            logged = true;
        }
        unlock(&programs_lock);
        thread_sleep(1);
        lock(&programs_lock);
    }
    unlock(&programs_lock);
}

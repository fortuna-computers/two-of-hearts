#include "jobs.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "resolver.h"

/* ---- One job, from its call ---- */

/* Who subscribed to the folder hears of it. Without the lock. */
static void tell_change(Process *process, int number)
{
    char key[12];

    snprintf(key, sizeof key, "%d", number);
    resolver_changed(&process->jobs_folder.resource, key);
}

static void show(CopyProgress *progress)
{
    Job *job = (Job *)((char *)progress - offsetof(Job, progress));

    lock(&processes_lock);
    job->shown = true;
    unlock(&processes_lock);
    tell_change(job->process, job->number);
}

/* With the lowest free number. With the lock held. */
static void add_job(Process *process, Job *job)
{
    Job **link = &process->jobs;

    job->number = 1;
    for (; *link && (*link)->number == job->number; link = &(*link)->next)
        job->number++;
    job->next = *link;
    *link = job;
}

Error job_start(Process *process, const char *action, const char *from, const char *to, Job **job)
{
    Job *new = mem_alloc(sizeof *new);

    *job = new;
    if (!new)
        return ERROR_NO_MEMORY;
    *new = (Job){ .progress = COPY_PROGRESS_START, .process = process, .thread = process_thread_self(), .started = clock_now(),
                  .action = action, .from = from, .to = to };
    new->progress.running = show;
    lock(&processes_lock);
    add_job(process, new);
    /* jobs_cancel_locked didn't see it. The second is for a module: process_stop_calls comes before it. */
    if (process_is_leaving(process) || handle_was_closed())
        copy_cancel(&new->progress);
    unlock(&processes_lock);
    /* Nor did process_interrupt, if the "stop" came first. Without the lock: that of signals comes before it. */
    if (process_interrupt_waits() && signals_has_stop(process)) {
        lock(&processes_lock);
        jobs_interrupt_locked(process);
        unlock(&processes_lock);
    }
    return OK;
}

Error job_end(Job *job, Error e)
{
    Process *process = job->process;
    Job **link = &process->jobs;
    int number = job->number;

    lock(&processes_lock);
    while (*link != job)
        link = &(*link)->next;
    *link = job->next;
    job->ended = true;
    bool last = !job->open, shown = job->shown;
    if (e == ERROR_CANCELLED && job->interrupted)
        e = ERROR_INTERRUPTED;
    unlock(&processes_lock);
    if (last) /* otherwise it may be gone already */
        mem_free(job);
    if (shown)
        tell_change(process, number);
    return e;
}

void jobs_cancel_locked(Process *process)
{
    for (Job *job = process->jobs; job; job = job->next)
        copy_cancel(&job->progress);
}

void jobs_interrupt_locked(Process *process)
{
    for (Job *job = process->jobs; job; job = job->next)
        if (job->thread == &process->main && copy_cancel(&job->progress))
            job->interrupted = true;
}

/* ---- /proc/12/jobs/1 ---- */

static Error list_job(Resource *resource, const char *inside, Names *names)
{
    static const char keys[][7] = { "action", "from", "to", "done", "total" };
    const Job *job = (const Job *)resource;
    Error e = OK;

    lock(&processes_lock);
    bool ended = job->ended;
    unlock(&processes_lock);
    if (ended)
        return ERROR_GONE;
    if (*inside)
        return ERROR_NOT_FOUND;
    for (size_t i = 0; i < sizeof keys / sizeof keys[0] && e == OK; i++)
        e = names_add(names, keys[i], NULL);
    return e;
}

/* With the lock, or its texts could go away. */
static Error give_value(const Job *job, const char *key, DbValue *value)
{
    if (job->ended)
        return ERROR_GONE;
    if (strcmp(key, "action") == 0)
        return db_value_set_text(value, job->action);
    if (strcmp(key, "from") == 0)
        return db_value_set_text(value, job->from);
    if (strcmp(key, "to") == 0)
        return db_value_set_text(value, job->to);
    value->type = DB_INT;
    if (strcmp(key, "done") == 0)
        value->integer = atomic_load(&job->progress.done);
    else if (strcmp(key, "total") == 0)
        value->integer = atomic_load(&job->progress.total);
    else if (!*key)
        value->type = DB_OBJECT;
    else
        return ERROR_NOT_FOUND;
    return OK;
}

static Error get_job(Resource *resource, const char *key, DbValue *value)
{
    lock(&processes_lock);
    Error e = give_value((const Job *)resource, key, value);
    unlock(&processes_lock);
    return e;
}

static void close_job(Resource *resource)
{
    Job *job = (Job *)resource;

    lock(&processes_lock);
    job->open = false;
    bool last = job->ended;
    unlock(&processes_lock);
    if (last)
        mem_free(job);
}

/* The first that is shown, from this number on, or NULL. With the lock held. */
static Job *next_shown(const Process *process, int number)
{
    Job *job = process->jobs;

    while (job && (job->number < number || !job->shown))
        job = job->next;
    return job;
}

/* The one whose number is all of the text, or NULL. With the lock held. */
static Job *find_shown(const Process *process, const char *text)
{
    const char *rest = "";
    int number = process_read_number(text, &rest);
    Job *job = number && !*rest ? next_shown(process, number) : NULL;

    return job && job->number == number ? job : NULL;
}

Error job_open(const Process *process, const char *name, unsigned how, Resource **resource)
{
    lock(&processes_lock);
    Job *job = find_shown(process, name);
    Error e = !job ? ERROR_FILE_NOT_FOUND : how & OPEN_NEW ? ERROR_FILE_EXISTS : OK;
    if (e == OK && !job->open) {
        job->resource = (Resource){ .type = RESOURCE_DATABASE, .list = list_job, .get = get_job,
                                    .close = close_job };
        job->open = true;
    }
    if (e == OK)
        *resource = &job->resource;
    unlock(&processes_lock);
    return e;
}

/* ---- /proc/12/jobs ---- */

Error jobs_list(Resource *resource, const char *inside, Names *names)
{
    const Process *process = ((ProcessResource *)resource)->process;
    Details details = { .type = RESOURCE_DATABASE, .read_only = true };
    int number = 0;
    Error e = OK;

    /* One at a time: names_add runs without the lock. */
    while (e == OK) {
        char name[12];

        lock(&processes_lock);
        bool gone = process->gone;
        const Job *job = next_shown(process, number + 1);
        number = job ? job->number : 0;
        details.changed = job ? job->started : 0;
        unlock(&processes_lock);
        if (gone)
            return ERROR_GONE;
        if (*inside)
            return ERROR_NOT_FOUND;
        if (!number)
            break;
        snprintf(name, sizeof name, "%d", number);
        e = names_add(names, name, &details);
    }
    return e;
}

/* With the lock held. */
static Error check_removal(const Process *process, const DbChange *change)
{
    if (change->action != DB_REMOVE || strchr(change->key, '/'))
        return ERROR_NOT_SUPPORTED;
    const Job *job = find_shown(process, change->key);
    if (!job)
        return ERROR_FILE_NOT_FOUND;
    return atomic_load(&job->progress.state) == COPY_FINISHING ? ERROR_NOT_SUPPORTED : OK;
}

/* Removing one cancels it, without waiting for that. */
Error jobs_update(Resource *resource, const DbChange *changes)
{
    const Process *process = ((ProcessResource *)resource)->process;
    Error e = OK;

    lock(&processes_lock);
    if (process->gone)
        e = ERROR_GONE;
    for (const DbChange *c = changes; c->action && e == OK; c++)
        e = check_removal(process, c);
    for (const DbChange *c = changes; c->action && e == OK; c++)
        if (!copy_cancel(&find_shown(process, c->key)->progress))
            e = ERROR_NOT_SUPPORTED; /* it was in time until now */
    unlock(&processes_lock);
    return e;
}

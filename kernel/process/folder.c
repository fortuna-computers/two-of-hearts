/* /proc: the programs that are running, each with a folder that describes it. Removing the folder ends
 * the program. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "kernel.h"
#include "module.h"
#include "process_internal.h"
#include "resolver.h"

/* Reads a number as this file writes them: no sign, no zeros before it. *rest is what comes after it.
 * 0 if there is none. */
static int read_number(const char *text, const char **rest)
{
    int number = 0;

    if (*text == '0')
        return 0;
    for (; *text >= '0' && *text <= '9'; text++) {
        int digit = *text - '0';

        if (number > (INT_MAX - digit) / 10)
            return 0;
        number = number * 10 + digit;
    }
    *rest = text;
    return number;
}

static Process *process_of(Resource *resource)
{
    return ((ProcessResource *)resource)->process;
}

static bool is_gone(const Process *process)
{
    ProcessState state;
    int parent;

    return !process_look(process, &state, &parent);
}

static Details folder_details(const Process *process)
{
    return (Details){ .type = RESOURCE_FOLDER, .changed = process->started };
}

/* ---- /proc/12/info ---- */

static const char *const info_keys[] = { "name", "path", "state", "memory", "parent", "cpu" };

static Error list_info(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;

    if (is_gone(process_of(resource)))
        return ERROR_GONE;
    if (*inside)
        return ERROR_NOT_FOUND;
    for (size_t i = 0; i < sizeof info_keys / sizeof info_keys[0] && e == OK; i++)
        e = names_add(names, info_keys[i], NULL);
    return e;
}

static Error give_number(DbValue *value, int64_t number)
{
    value->type = DB_INT;
    value->integer = number;
    return OK;
}

static Error give_cpu_time(const Process *process, DbValue *value)
{
    uint64_t us;

    if (!process_cpu_time(process, &us))
        return ERROR_GONE;
    return give_number(value, us == CPU_TIME_UNKNOWN ? -1 : (int64_t)(us / 1000));
}

static Error get_info(Resource *resource, const char *key, DbValue *value)
{
    static const char *const states[] = {
        [PROCESS_RUNNING] = "running", [PROCESS_PAUSED] = "paused", [PROCESS_ENDING] = "ending"
    };
    const Process *process = process_of(resource);
    ProcessState state;
    int parent;

    if (!process_look(process, &state, &parent))
        return ERROR_GONE;
    if (!*key) {
        value->type = DB_OBJECT;
        return OK;
    }
    if (strcmp(key, "name") == 0)
        return db_value_set_text(value, process->name);
    if (strcmp(key, "path") == 0)
        return db_value_set_text(value, process->path);
    if (strcmp(key, "state") == 0)
        return db_value_set_text(value, states[state]);
    if (strcmp(key, "memory") == 0)
        return give_number(value, (int64_t)process->memory);
    if (strcmp(key, "parent") == 0)
        return give_number(value, parent);
    if (strcmp(key, "cpu") == 0)
        return give_cpu_time(process, value);
    return ERROR_NOT_FOUND;
}

/* ---- /proc/12. The resolver finds the values of each name in what `list` tells, here and in /proc ---- */

static Error list_process(Resource *resource, const char *inside, Names *names)
{
    const Process *process = process_of(resource);
    const Details info = { .type = RESOURCE_DATABASE, .changed = process->started,
                           .read_only = true };

    if (is_gone(process))
        return ERROR_GONE;
    return *inside ? ERROR_NOT_FOUND : names_add(names, "info", &info);
}

static Error update_process(Resource *resource, const DbChange *changes)
{
    (void)changes;
    return is_gone(process_of(resource)) ? ERROR_GONE : ERROR_NOT_SUPPORTED;
}

static Error get_details(Resource *resource, Details *details)
{
    *details = folder_details(process_of(resource));
    return OK;
}

/* ---- /proc ---- */

static Error list_all(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;
    int number = 0;
    Process *process;

    (void)resource;
    if (*inside)
        return ERROR_NOT_FOUND;
    /* One at a time: names_add runs without the lock of the list. */
    while (e == OK && (process = process_use_next(number))) {
        const Details details = folder_details(process);
        char name[12];

        number = process->number;
        snprintf(name, sizeof name, "%d", number);
        process_leave(process);
        e = names_add(names, name, &details);
    }
    return e;
}

static Error check_change(const DbChange *change)
{
    const char *rest;

    if (change->action != DB_REMOVE || strchr(change->key, '/'))
        return ERROR_NOT_SUPPORTED;
    int number = read_number(change->key, &rest);
    Process *process = number && !*rest ? process_use(number) : NULL;
    if (!process)
        return ERROR_FILE_NOT_FOUND;
    process_leave(process);
    return OK;
}

/* Removing one ends it, without waiting for that. */
static Error update_all(Resource *resource, const DbChange *changes)
{
    const char *rest;

    (void)resource;
    for (const DbChange *c = changes; c->action; c++) {
        Error e = check_change(c);

        if (e != OK)
            return e;
    }
    for (const DbChange *c = changes; c->action; c++)
        process_end(read_number(c->key, &rest)); /* false: it has just ended by itself */
    return OK;
}

/* ---- Opening. The resolver never runs these two at the same time ---- */

static void close_resource(Resource *resource)
{
    ProcessResource *r = (ProcessResource *)resource;

    r->open = false;
    process_leave(r->process);
}

/* The program has one user more already, which becomes this resource, if it wasn't open. */
static void use_resource(Process *process, ProcessResource *r, const Resource *functions)
{
    if (r->open) {
        process_leave(process);
        return;
    }
    *r = (ProcessResource){ .resource = *functions, .process = process, .open = true };
}

static Error open_proc(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource all = { .type = RESOURCE_FOLDER, .list = list_all, .update = update_all };
    static const Resource folder = { .type = RESOURCE_FOLDER, .list = list_process,
                                     .update = update_process, .details = get_details,
                                     .close = close_resource };
    static const Resource info = { .type = RESOURCE_DATABASE, .list = list_info, .get = get_info,
                                   .close = close_resource };
    const char *rest = "";

    (void)instance;
    int number = read_number(inside, &rest);
    bool is_folder = !*rest, is_info = strcmp(rest, "/info") == 0;
    if (*inside && (!number || (!is_folder && !is_info)))
        return ERROR_FILE_NOT_FOUND;
    Process *process = number ? process_use(number) : NULL;
    if (number && !process)
        return ERROR_FILE_NOT_FOUND;
    if (how & OPEN_NEW) {
        if (process)
            process_leave(process);
        return ERROR_FILE_EXISTS;
    }
    if (!process) {
        *resource = &all;
        return OK;
    }
    ProcessResource *r = is_info ? &process->info : &process->folder;
    use_resource(process, r, is_info ? &info : &folder);
    *resource = &r->resource;
    return OK;
}

void process_folder_init(void)
{
    if (!resolver_add("process", open_proc, NULL))
        kernel_crash("no memory for /proc");
}

MODULE(process_folder_init);

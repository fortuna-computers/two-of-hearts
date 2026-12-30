/* /proc/12/threads: a folder for each thread of the program, with its `info` and `shared`. Only in `shared` can
 * anything be changed. */
#include <stdio.h>
#include <string.h>

#include "process_internal.h"

struct ThreadResource {
    Resource resource; /* first */
    Process *process;  /* of which it is one of the users */
    int number;        /* 0: the folder with all of them */
    ThreadResource *next;
};

static ThreadResource *thread_of(Resource *resource)
{
    return (ThreadResource *)resource;
}

/* ERROR_GONE: it has ended. */
static Error look_at(Resource *resource, ThreadLook *look)
{
    const ThreadResource *r = thread_of(resource);

    return process_thread_look(r->process, r->number, look) ? OK : ERROR_GONE;
}

static void look_over(Resource *resource, const ThreadLook *look)
{
    if (look->waits_for)
        shared_leave(thread_of(resource)->process, look->waits_for);
}

/* A thread can't be ended by force: one stopped anywhere could leave a lock taken, as that of malloc. */
static Error refuse(Resource *resource, const DbChange *changes)
{
    (void)resource;
    (void)changes;
    return ERROR_NOT_SUPPORTED;
}

/* ---- threads ---- */

static Error list_threads(Resource *resource, const char *inside, Names *names)
{
    const Process *process = thread_of(resource)->process;
    Details details = { .type = RESOURCE_FOLDER };
    int number = 0;
    Error e = OK;

    if (process_thread_next(process, 0, &details.changed) == 0)
        return ERROR_GONE; /* so has the program */
    if (*inside)
        return ERROR_NOT_FOUND;
    /* One at a time: names_add runs without the lock. */
    while (e == OK && (number = process_thread_next(process, number, &details.changed))) {
        char name[12];

        snprintf(name, sizeof name, "%d", number);
        e = names_add(names, name, &details);
    }
    return e;
}

static Error threads_details(Resource *resource, Details *details)
{
    *details = (Details){ .type = RESOURCE_FOLDER, .changed = thread_of(resource)->process->started };
    return OK;
}

/* ---- threads/2 ---- */

static Error list_thread(Resource *resource, const char *inside, Names *names)
{
    ThreadLook look;
    Error e = look_at(resource, &look);

    if (e != OK)
        return e;
    look_over(resource, &look);
    if (*inside)
        return ERROR_NOT_FOUND;
    e = names_add(names, "info", &(Details){ .type = RESOURCE_DATABASE, .changed = look.started,
                                             .read_only = true });
    return e == OK ? names_add(names, "shared", &(Details){ .type = RESOURCE_FOLDER, .changed = look.started })
                   : e;
}

static Error thread_details(Resource *resource, Details *details)
{
    ThreadLook look;
    Error e = look_at(resource, &look);

    if (e == OK) {
        *details = (Details){ .type = RESOURCE_FOLDER, .changed = look.started };
        look_over(resource, &look);
    }
    return e;
}

/* ---- threads/2/info ---- */

static Error list_info(Resource *resource, const char *inside, Names *names)
{
    static const char keys[][11] = { "name", "state", "cpu", "stack", "stack_used", "waits_for" };
    ThreadLook look;
    Error e = look_at(resource, &look);

    if (e != OK)
        return e;
    look_over(resource, &look);
    if (*inside)
        return ERROR_NOT_FOUND;
    for (size_t i = 0; i < sizeof keys / sizeof keys[0] && e == OK; i++)
        e = names_add(names, keys[i], NULL);
    return e;
}

static Error give_number(DbValue *value, int64_t number)
{
    value->type = DB_INT;
    value->integer = number;
    return OK;
}

static Error give_value(const ThreadLook *look, const char *key, DbValue *value)
{
    static const char states[][8] = {
        [THREAD_RUNNING] = "running", [THREAD_WAITING] = "waiting", [THREAD_PAUSED] = "paused"
    };

    if (!*key) {
        value->type = DB_OBJECT;
        return OK;
    }
    if (strcmp(key, "name") == 0)
        return db_value_set_text(value, look->name);
    if (strcmp(key, "state") == 0)
        return db_value_set_text(value, states[look->state]);
    if (strcmp(key, "cpu") == 0)
        return give_number(value, look->cpu_us == CPU_TIME_UNKNOWN ? -1 : (int64_t)(look->cpu_us / 1000));
    if (strcmp(key, "stack") == 0)
        return give_number(value, (int64_t)look->stack);
    if (strcmp(key, "stack_used") == 0)
        return give_number(value, (int64_t)look->stack_used);
    if (strcmp(key, "waits_for") == 0)
        return db_value_set_text(value, look->waits_for ? shared_path(look->waits_for) : "");
    return ERROR_NOT_FOUND;
}

static Error get_info(Resource *resource, const char *key, DbValue *value)
{
    ThreadLook look;
    Error e = look_at(resource, &look);

    if (e == OK) {
        e = give_value(&look, key, value);
        look_over(resource, &look);
    }
    return e;
}

/* ---- Opening. The resolver never runs these two at the same time ---- */

static void close_thread(Resource *resource)
{
    ThreadResource *r = thread_of(resource), **link = &r->process->thread_resources;
    Process *process = r->process;

    while (*link != r)
        link = &(*link)->next;
    *link = r->next;
    mem_free(r);
    process_leave(process);
}

/* Which thread a path is of, and what of it. False: nothing. As values, for the reason that folder.c says. */
static bool functions_of(const Process *process, const char *inside, int *number, Resource *functions)
{
    const char *rest;
    int64_t started;

    *number = 0;
    *functions = (Resource){ .type = RESOURCE_FOLDER, .list = list_threads, .update = refuse,
                             .details = threads_details, .close = close_thread };
    if (!*inside)
        return true;
    *number = *inside == '/' ? process_read_number(inside + 1, &rest) : 0;
    if (*number == 0 || process_thread_next(process, *number - 1, &started) != *number)
        return false;
    if (!*rest) {
        functions->list = list_thread;
        functions->details = thread_details;
        return true;
    }
    *functions = (Resource){ .type = RESOURCE_DATABASE, .list = list_info, .get = get_info,
                             .close = close_thread };
    return strcmp(rest, "/info") == 0;
}

/* The path inside the `shared` of the thread with this number, or NULL if it isn't about one. */
static const char *shared_of(const char *inside, int *number)
{
    const char *rest;

    *number = *inside == '/' ? process_read_number(inside + 1, &rest) : 0;
    return *number ? process_path_in_shared(rest) : NULL;
}

Error process_threads_open(Process *process, const char *inside, unsigned how, Resource **resource)
{
    int owner;
    const char *in_shared = shared_of(inside, &owner);

    if (in_shared) { /* it isn't of this module, and doesn't keep the program */
        Error shared_error = process_thread_open_shared(process, owner, in_shared, how, resource);

        process_leave(process);
        return shared_error;
    }
    int number;
    Resource functions;
    bool found = functions_of(process, inside, &number, &functions);
    ThreadResource *r = process->thread_resources;
    Error e = !found ? ERROR_FILE_NOT_FOUND : how & OPEN_NEW ? ERROR_FILE_EXISTS : OK;

    while (e == OK && r && !(r->number == number && r->resource.list == functions.list))
        r = r->next;
    if (e == OK && r) { /* it has its user already */
        process_leave(process);
    } else if (e == OK && !(r = mem_alloc(sizeof *r))) {
        e = ERROR_NO_MEMORY;
    } else if (e == OK) {
        *r = (ThreadResource){ .resource = functions, .process = process, .number = number,
                               .next = process->thread_resources };
        process->thread_resources = r;
    }
    if (e != OK) {
        process_leave(process);
        return e;
    }
    *resource = &r->resource;
    return OK;
}

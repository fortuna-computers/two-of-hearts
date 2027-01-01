/* /proc: the programs that are running, each with a folder that describes it, and the modules of the kernel that
 * are there as if they were programs. Removing the folder ends the program, and creating `pause` in it pauses it.
 * The names that programs registered are there too, from names.c. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "jobs.h"
#include "kernel.h"
#include "module.h"
#include "names.h"
#include "process_internal.h"
#include "resolver.h"
#include "resolver/folder.h"

int process_read_number(const char *text, const char **rest)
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

const char *process_path_in_shared(const char *rest)
{
    static const char name[] = "/shared";
    const size_t length = sizeof name - 1;

    if (strncmp(rest, name, length) != 0 || (rest[length] && rest[length] != '/'))
        return NULL;
    return rest[length] ? rest + length + 1 : rest + length;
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

/* The tables have no pointers, and the functions below are given as values: what has an address in it takes
 * memory of its own where constants can stay in the flash. */
static const char info_keys[][10] = { "name", "path", "libraries", "state", "memory", "parent", "cpu" };

/* The number in "libraries/3". False: the key isn't of that form. */
static bool read_library_key(const char *key, size_t *index)
{
    static const char list[] = "libraries/";
    const char *rest = "";

    if (strncmp(key, list, sizeof list - 1) != 0)
        return false;
    key += sizeof list - 1;
    *index = strcmp(key, "0") == 0 ? 0 : (size_t)process_read_number(key, &rest);
    return !*rest && (*index > 0 || strcmp(key, "0") == 0);
}

static Error list_libraries(const Process *process, Names *names)
{
    const size_t count = process_library_count(process);
    char position[12];
    Error e = OK;

    for (size_t i = 0; i < count && e == OK; i++) {
        snprintf(position, sizeof position, "%u", (unsigned)i);
        e = names_add(names, position, NULL);
    }
    return e;
}

static Error list_info(Resource *resource, const char *inside, Names *names)
{
    Error e = OK;

    if (is_gone(process_of(resource)))
        return ERROR_GONE;
    if (strcmp(inside, "libraries") == 0)
        return list_libraries(process_of(resource), names);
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
    static const char states[][8] = {
        [PROCESS_RUNNING] = "running", [PROCESS_PAUSED] = "paused", [PROCESS_ENDING] = "ending"
    };
    const Process *process = process_of(resource);
    ProcessState state;
    int parent;
    size_t library;

    if (!process_look(process, &state, &parent))
        return ERROR_GONE;
    if (!*key || strcmp(key, "libraries") == 0) {
        value->type = *key ? DB_LIST : DB_OBJECT;
        return OK;
    }
    if (read_library_key(key, &library))
        return process_give_library(process, library, value);
    if (strcmp(key, "name") == 0) {
        char name[PROCESS_NAME_SIZE];

        process_name(process, name);
        return db_value_set_text(value, name);
    }
    if (strcmp(key, "path") == 0)
        return process_give_path(process, value);
    if (strcmp(key, "state") == 0)
        return db_value_set_text(value, states[state]);
    if (strcmp(key, "memory") == 0)
        return give_number(value, (int64_t)process_memory(process));
    if (strcmp(key, "parent") == 0)
        return give_number(value, parent);
    if (strcmp(key, "cpu") == 0)
        return give_cpu_time(process, value);
    return ERROR_NOT_FOUND;
}

/* ---- /proc/12/settings ---- */

static const char priorities[][7] = {
    [PRIORITY_PROGRAM_LOW] = "low", [PRIORITY_PROGRAM_NORMAL] = "normal",
    [PRIORITY_PROGRAM_HIGH] = "high",
};

static Error list_settings(Resource *resource, const char *inside, Names *names)
{
    if (is_gone(process_of(resource)))
        return ERROR_GONE;
    if (*inside)
        return ERROR_NOT_FOUND;
    Error e = names_add(names, "priority", NULL);
    return e == OK ? names_add(names, "memory_limit", NULL) : e;
}

static Error get_setting(Resource *resource, const char *key, DbValue *value)
{
    ProcessSettings settings;

    if (!process_settings(process_of(resource), &settings))
        return ERROR_GONE;
    if (!*key) {
        value->type = DB_OBJECT;
        return OK;
    }
    if (strcmp(key, "priority") == 0)
        return db_value_set_text(value, priorities[settings.priority]);
    if (strcmp(key, "memory_limit") == 0)
        return give_number(value, settings.memory_limit);
    return ERROR_NOT_FOUND;
}

static Error read_priority(const DbValue *value, int *priority)
{
    if (value->type != DB_TEXT)
        return ERROR_BAD_REQUEST;
    for (int i = PRIORITY_PROGRAM_LOW; i <= PRIORITY_PROGRAM_HIGH; i++)
        if (strcmp(value->text, priorities[i]) == 0) {
            *priority = i;
            return OK;
        }
    return ERROR_BAD_REQUEST;
}

/* Reads all the changes, and then makes them at once. */
static Error update_settings(Resource *resource, const DbChange *changes)
{
    ProcessSettings change = { .memory_limit = -1 };

    for (const DbChange *c = changes; c->action; c++) {
        Error e = OK;

        if (c->action != DB_SET)
            return ERROR_NOT_SUPPORTED;
        if (strcmp(c->key, "priority") == 0)
            e = read_priority(&c->value, &change.priority);
        else if (strcmp(c->key, "memory_limit") != 0)
            e = ERROR_NOT_SUPPORTED;
        else if (c->value.type != DB_INT || c->value.integer < 0)
            e = ERROR_BAD_REQUEST;
        else
            change.memory_limit = c->value.integer;
        if (e != OK)
            return e;
    }
    return process_change_settings(process_of(resource), &change) ? OK : ERROR_GONE;
}

/* ---- /proc/12/pause: only there while the program is paused, and with nothing in it ---- */

static Error list_pause(Resource *resource, const char *inside, Names *names)
{
    (void)names;
    if (!process_has_pause(process_of(resource)))
        return ERROR_GONE;
    return *inside ? ERROR_NOT_FOUND : OK;
}

static Error get_pause(Resource *resource, const char *key, DbValue *value)
{
    if (!process_has_pause(process_of(resource)))
        return ERROR_GONE;
    if (*key)
        return ERROR_NOT_FOUND;
    value->type = DB_OBJECT;
    return OK;
}

/* ---- /proc/12. The resolver finds the values of each name in what `list` tells ---- */

static Error list_process(Resource *resource, const char *inside, Names *names)
{
    const Process *process = process_of(resource);
    const Details fixed = { .type = RESOURCE_DATABASE, .changed = process->started,
                            .read_only = true };
    const Details settings = { .type = RESOURCE_DATABASE, .changed = process->started };
    const Details folder = folder_details(process);
    const Details signals = { .type = RESOURCE_STREAM, .changed = process->started };

    if (is_gone(process))
        return ERROR_GONE;
    if (*inside)
        return ERROR_NOT_FOUND;
    Error e = names_add(names, "info", &fixed);
    if (e == OK)
        e = names_add(names, "jobs", &folder);
    if (e == OK && process_has_pause(process))
        e = names_add(names, "pause", &fixed);
    if (e == OK && !process->module)
        e = names_add(names, "settings", &settings);
    if (e == OK)
        e = names_add(names, "shared", &folder);
    if (e == OK)
        e = names_add(names, "signals", &signals);
    return e == OK && !process->module ? names_add(names, "threads", &folder) : e;
}

static Error check_process_change(const DbChange *change)
{
    static const char fixed[][9] = { "info", "jobs", "settings", "shared", "signals", "threads" };

    if (change->action == DB_COMMENT)
        return ERROR_NOT_SUPPORTED;
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
        if (strcmp(change->key, fixed[i]) == 0)
            return ERROR_FILE_READ_ONLY;
    if (change->action == DB_MOVE || strcmp(change->key, "pause") != 0 ||
        (change->action == DB_SET && change->value.type != DB_OBJECT))
        return ERROR_NOT_SUPPORTED;
    return OK;
}

/* Creating `pause` pauses it, and removing it continues. */
static Error update_process(Resource *resource, const DbChange *changes)
{
    Process *process = process_of(resource);
    bool paused = process_has_pause(process);

    if (is_gone(process))
        return ERROR_GONE;
    for (const DbChange *c = changes; c->action; c++) {
        bool pause = c->action == DB_SET;
        Error e = check_process_change(c);

        if (e != OK)
            return e;
        if (process->module)
            return ERROR_NOT_SUPPORTED;
        if (pause == paused)
            return pause ? ERROR_FILE_EXISTS : ERROR_NOT_FOUND;
        paused = pause;
    }
    for (const DbChange *c = changes; c->action; c++) {
        Error e = process_change_pause(process, c->action == DB_SET);

        if (e != OK) /* another program was faster, or it is ending */
            return e;
    }
    return OK;
}

static Error get_details(Resource *resource, Details *details)
{
    *details = folder_details(process_of(resource));
    return OK;
}

/* ---- /proc ---- */

/* The program whose number is all of the text, to be left, or NULL. */
static Process *use_numbered(const char *text)
{
    const char *rest = "";
    int number = process_read_number(text, &rest);

    return number && !*rest ? process_use(number) : NULL;
}

/* What is there with the name that a key begins with. */
static Error look_at_key(const char *key, const char **field, NameEntry *entry)
{
    char name[REGISTERED_SIZE];
    Error e = process_names_split(key, name, field);

    if (e != OK)
        return e;
    Process *process = use_numbered(name);
    if (process) {
        *entry = (NameEntry){ .details = folder_details(process) };
        process_leave(process);
        return OK;
    }
    return process_names_look("", name, entry) ? OK : ERROR_NOT_FOUND;
}

static Error list_numbers(Names *names)
{
    Error e = OK;
    int number = 0;
    Process *process;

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

static Error list_all(Resource *resource, const char *inside, Names *names)
{
    const char *field;
    NameEntry entry;

    (void)resource;
    if (!*inside) {
        Error e = list_numbers(names);

        return e == OK ? process_names_list("", names) : e;
    }
    Error e = look_at_key(inside, &field, &entry);
    if (e != OK)
        return e;
    return *field ? ERROR_NOT_FOUND : folder_list_fields(&entry.details, names);
}

static Error get_in_all(Resource *resource, const char *key, DbValue *value)
{
    const char *field;
    NameEntry entry;
    Error e = look_at_key(key, &field, &entry);

    (void)resource;
    return e == OK ? folder_get(&entry.details, *entry.target ? entry.target : NULL, field, value)
                   : e;
}

static Error check_change(const DbChange *change)
{
    const char *field;
    NameEntry entry;

    if (change->action != DB_REMOVE || strchr(change->key, '/'))
        return ERROR_NOT_SUPPORTED;
    Process *process = use_numbered(change->key);
    if (process) {
        bool module = process->module;

        process_leave(process);
        return module ? ERROR_NOT_SUPPORTED : OK;
    }
    return look_at_key(change->key, &field, &entry) == OK ? ERROR_FILE_READ_ONLY /* a registered name */
                                                          : ERROR_FILE_NOT_FOUND;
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
        process_end(process_read_number(c->key, &rest)); /* ERROR_GONE: it has just ended by itself */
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

/* What a program's folder has. rest: what comes after its number in a path. NULL: nothing. */
static ProcessResource *resource_at(Process *process, const char *rest, Resource *functions)
{
    *functions = (Resource){ .type = RESOURCE_DATABASE, .close = close_resource };
    if (!*rest) {
        *functions = (Resource){ .type = RESOURCE_FOLDER, .list = list_process, .update = update_process,
                                 .details = get_details, .close = close_resource };
        return &process->folder;
    }
    if (strcmp(rest, "/info") == 0) {
        functions->list = list_info;
        functions->get = get_info;
        return &process->info;
    }
    if (strcmp(rest, "/jobs") == 0) {
        *functions = (Resource){ .type = RESOURCE_FOLDER, .list = jobs_list, .update = jobs_update,
                                 .details = get_details, .close = close_resource };
        return &process->jobs_folder;
    }
    if (strcmp(rest, "/settings") == 0 && !process->module) {
        functions->list = list_settings;
        functions->get = get_setting;
        functions->update = update_settings;
        return &process->settings;
    }
    if (strcmp(rest, "/pause") == 0 && process_has_pause(process)) {
        functions->list = list_pause;
        functions->get = get_pause;
        return &process->pause;
    }
    return NULL;
}

static Error open_numbered(int number, const char *rest, unsigned how, Resource **resource)
{
    Resource functions;
    Process *process = process_use(number);

    if (!process)
        return ERROR_FILE_NOT_FOUND;
    if (strcmp(rest, "/signals") == 0) { /* a stream of its own, which may outlive the program */
        Error e = signals_open(process, how, resource);

        process_leave(process);
        return e;
    }
    if (strncmp(rest, "/jobs/", 6) == 0) {
        Error e = job_open(process, rest + 6, how, resource);

        process_leave(process);
        return e;
    }
    const char *in_shared = process_path_in_shared(rest);
    if (in_shared) {
        Error e = process_open_shared(process, in_shared, how, resource);

        process_leave(process);
        return e;
    }
    if (!process->module && strncmp(rest, "/threads", 8) == 0 && (!rest[8] || rest[8] == '/'))
        return process_threads_open(process, rest + 8, how, resource);
    ProcessResource *r = resource_at(process, rest, &functions);
    if (!r || (how & OPEN_NEW)) {
        process_leave(process);
        return r ? ERROR_FILE_EXISTS : ERROR_FILE_NOT_FOUND;
    }
    use_resource(process, r, &functions);
    *resource = &r->resource;
    return OK;
}

static Error open_proc(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static Resource all = { .type = RESOURCE_FOLDER, .list = list_all, .get = get_in_all,
                            .update = update_all };
    const char *rest;

    (void)instance;
    if (!*inside) {
        *resource = &all;
        return how & OPEN_NEW ? ERROR_FILE_EXISTS : OK;
    }
    int number = process_read_number(inside, &rest);
    if (number && (!*rest || *rest == '/'))
        return open_numbered(number, rest, how, resource);
    return process_names_open(inside, how, resource);
}

void process_folder_init(void)
{
    if (!resolver_add("process", open_proc, NULL))
        kernel_crash("no memory for /proc");
}

MODULE(process_folder_init);

/* The calls that are about programs. */
#include <string.h>

#include "calls.h"
#include "names.h"
#include "platform_limits.h"
#include "program-memory.h"

/* ---- The description, copied from the program ---- */

static void free_list(char **list)
{
    for (char **text = list; text && *text; text++)
        mem_free(*text);
    mem_free(list);
}

/* How many come before the NULL. */
static Error count_texts(Process *process, const char *const *list, size_t *count)
{
    const char *text;

    for (*count = 0; *count < ARGUMENTS_SIZE / sizeof *list; ++*count) {
        if (!copy_in(process, &text, list + *count, sizeof text))
            return ERROR_STOPPED;
        if (!text)
            return OK;
    }
    return ERROR_PROCESS_TOO_MANY_ARGS;
}

/* To be freed with free_list, also after an error. room: the bytes that the texts may still take. */
static Error copy_list(Process *process, const char *const *list, size_t *room, char ***copy)
{
    size_t count;
    const char *text;
    Error e = count_texts(process, list, &count);

    if (e != OK)
        return e;
    *copy = mem_alloc((count + 1) * sizeof **copy);
    if (!*copy)
        return ERROR_NO_MEMORY;
    memset(*copy, 0, (count + 1) * sizeof **copy);
    for (size_t i = 0; i < count; i++) {
        if (!copy_in(process, &text, list + i, sizeof text))
            return ERROR_STOPPED;
        if (!text)
            return OK; /* it has just changed */
        (*copy)[i] = copy_text_in(process, text, *room, &e);
        if (!(*copy)[i])
            return e == ERROR_BAD_REQUEST ? ERROR_PROCESS_TOO_MANY_ARGS : e;
        *room -= strlen((*copy)[i]) + 1;
    }
    return OK;
}

/* To be freed by free_description, also after an error. */
static Error copy_resources(Process *process, const InheritedResource *from, int count,
                            ProcessDescription *copy)
{
    InheritedResource *list;
    size_t size = (size_t)count * sizeof *list;
    Error e = OK;

    if (count < 0 || count > INHERITED_MOST || (count > 0 && !from))
        return ERROR_BAD_REQUEST;
    if (count == 0)
        return OK;
    list = mem_alloc(size);
    if (!list)
        return ERROR_NO_MEMORY;
    if (!copy_in(process, list, from, size)) {
        mem_free(list);
        return ERROR_STOPPED;
    }
    copy->resources = list;
    for (int i = 0; i < count && e == OK; i++) {
        const char *label = list[i].label;

        list[i].label = NULL;
        copy->resource_count = i + 1; /* those that free_description looks at */
        if (label)
            list[i].label = copy_text_in(process, label, INHERITED_LABEL_SIZE, &e);
        else
            e = ERROR_BAD_REQUEST;
    }
    return e;
}

static void free_description(ProcessDescription *d)
{
    for (int i = 0; i < d->resource_count; i++)
        mem_free((char *)d->resources[i].label);
    mem_free((InheritedResource *)d->resources);
    mem_free((char *)d->path);
    mem_free((char *)d->folder);
    free_list((char **)d->args);
    free_list((char **)d->env);
}

/* To be freed with free_description, also after an error. */
static Error copy_description(Process *process, const ProcessDescription *from,
                              ProcessDescription *copy)
{
    ProcessDescription d;
    size_t room = ARGUMENTS_SIZE;
    Error e = OK;

    *copy = (ProcessDescription){ 0 };
    if (!copy_in(process, &d, from, sizeof d))
        return ERROR_STOPPED;
    copy->ends_with_parent = d.ends_with_parent;
    if (!d.path || !d.args)
        return ERROR_BAD_REQUEST;
    copy->path = copy_text_in(process, d.path, ARGUMENTS_SIZE, &e);
    if (!copy->path)
        return e == ERROR_BAD_REQUEST ? ERROR_FILE_BAD_NAME : e;
    if (d.folder && !(copy->folder = copy_text_in(process, d.folder, room, &e)))
        return e == ERROR_BAD_REQUEST ? ERROR_PROCESS_TOO_MANY_ARGS : e;
    e = copy_list(process, d.args, &room, (char ***)&copy->args);
    if (e == OK && d.env)
        e = copy_list(process, d.env, &room, (char ***)&copy->env);
    if (e == OK)
        e = copy_resources(process, d.resources, d.resource_count, copy);
    return e;
}

/* ---- The calls ---- */

long call_process_start(Process *process, const long args[6])
{
    const ProcessDescription *description = (const ProcessDescription *)args[0];
    int *number = (int *)args[1], started;
    ProcessDescription copy;

    /* Before it starts, or nobody would know its number. */
    if (!process_memory_ok(process, number, sizeof *number, true))
        return 0;
    Error e = copy_description(process, description, &copy);
    if (e == OK)
        e = process_start_from(process->number, &copy, &started);
    if (e == OK)
        copy_out(process, number, &started, sizeof started);
    free_description(&copy);
    return e;
}

long call_process_register(Process *process, const long args[6])
{
    Error e;
    char *name = copy_text_in(process, (const char *)args[0], REGISTERED_SIZE, &e);

    if (!name)
        return e == ERROR_BAD_REQUEST ? ERROR_FILE_BAD_NAME : e;
    e = process_names_add(process->number, name);
    mem_free(name);
    return e;
}

long call_get_inherited(Process *process, const long args[6])
{
    HandleType type = (HandleType)args[0];
    long *to = (long *)args[2], handle = 0;
    Error e;

    char *label = copy_text_in(process, (const char *)args[1], INHERITED_LABEL_SIZE, &e);
    if (!label)
        e = e == ERROR_BAD_REQUEST ? ERROR_NOT_FOUND : e; /* longer than any label */
    else if (type != HANDLE_STREAM && type != HANDLE_BLOCK && type != HANDLE_DATABASE)
        e = ERROR_BAD_REQUEST;
    else
        e = inherited_find(process, label, type, &handle);
    mem_free(label);
    copy_out(process, to, &handle, sizeof handle);
    return e;
}

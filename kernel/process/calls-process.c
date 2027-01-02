/* The calls that are about programs. */
#include <string.h>

#include "calls.h"
#include "names.h"
#include "platform_limits.h"
#include "program-memory.h"
#include "utilities/utf8.h"

#define THREAD_STACK_LEAST 4096
#define THREAD_STACK_MOST (1024 * 1024)

/* ---- The description, copied from the program ---- */

static void free_list(char **list)
{
    for (char **text = list; text && *text; text++)
        mem_free(*text);
    mem_free(list);
}

/* How many come before the NULL. */
static Error count_texts(ProcessThread *thread, const char *const *list, size_t *count)
{
    const char *text;

    for (*count = 0; *count < ARGUMENTS_SIZE / sizeof *list; ++*count) {
        if (!copy_in(thread, &text, list + *count, sizeof text))
            return ERROR_STOPPED;
        if (!text)
            return OK;
    }
    return ERROR_PROCESS_TOO_MANY_ARGS;
}

/* To be freed with free_list, also after an error. room: the bytes that the texts may still take. */
static Error copy_list(ProcessThread *thread, const char *const *list, size_t *room, char ***copy)
{
    size_t count;
    const char *text;
    Error e = count_texts(thread, list, &count);

    if (e != OK)
        return e;
    *copy = mem_alloc((count + 1) * sizeof **copy);
    if (!*copy)
        return ERROR_NO_MEMORY;
    memset(*copy, 0, (count + 1) * sizeof **copy);
    for (size_t i = 0; i < count; i++) {
        if (!copy_in(thread, &text, list + i, sizeof text))
            return ERROR_STOPPED;
        if (!text)
            return OK; /* it has just changed */
        (*copy)[i] = copy_text_in(thread, text, *room, &e);
        if (!(*copy)[i])
            return e == ERROR_BAD_REQUEST ? ERROR_PROCESS_TOO_MANY_ARGS : e;
        *room -= strlen((*copy)[i]) + 1;
    }
    return OK;
}

/* To be freed by free_description, also after an error. */
static Error copy_resources(ProcessThread *thread, const InheritedResource *from, int count,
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
    if (!copy_in(thread, list, from, size)) {
        mem_free(list);
        return ERROR_STOPPED;
    }
    copy->resources = list;
    for (int i = 0; i < count && e == OK; i++) {
        const char *label = list[i].label;

        list[i].label = NULL;
        copy->resource_count = i + 1; /* those that free_description looks at */
        if (label)
            list[i].label = copy_text_in(thread, label, INHERITED_LABEL_SIZE, &e);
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
static Error copy_description(ProcessThread *thread, const ProcessDescription *from,
                              ProcessDescription *copy)
{
    ProcessDescription d;
    size_t room = ARGUMENTS_SIZE;
    Error e = OK;

    *copy = (ProcessDescription){ 0 };
    if (!copy_in(thread, &d, from, sizeof d))
        return ERROR_STOPPED;
    copy->ends_with_parent = d.ends_with_parent;
    if (!d.path || !d.args)
        return ERROR_BAD_REQUEST;
    copy->path = copy_text_in(thread, d.path, ARGUMENTS_SIZE, &e);
    if (!copy->path)
        return e == ERROR_BAD_REQUEST ? ERROR_FILE_BAD_NAME : e;
    if (d.folder && !(copy->folder = copy_text_in(thread, d.folder, room, &e)))
        return e == ERROR_BAD_REQUEST ? ERROR_PROCESS_TOO_MANY_ARGS : e;
    e = copy_list(thread, d.args, &room, (char ***)&copy->args);
    if (e == OK && d.env)
        e = copy_list(thread, d.env, &room, (char ***)&copy->env);
    if (e == OK)
        e = copy_resources(thread, d.resources, d.resource_count, copy);
    return e;
}

/* ---- The calls ---- */

long call_process_start(ProcessThread *thread, const long args[6])
{
    const ProcessDescription *description = (const ProcessDescription *)args[0];
    int *number = (int *)args[1], started;
    ProcessDescription copy;

    /* Before it starts, or nobody would know its number. */
    if (!process_memory_ok(thread, number, sizeof *number, true))
        return 0;
    Error e = copy_description(thread, description, &copy);
    if (e == OK)
        e = process_start_from(thread->process->number, &copy, &started);
    if (e == OK)
        copy_out(thread, number, &started, sizeof started);
    free_description(&copy);
    return e;
}

long call_process_replace(ProcessThread *thread, const long args[6])
{
    ProcessDescription copy;
    Error e = copy_description(thread, (const ProcessDescription *)args[0], &copy);

    if (e == OK)
        e = process_replace_from(thread->process, &copy);
    free_description(&copy);
    return e;
}

#define STACK_ALIGNMENT 16

/* ERROR_BAD_REQUEST: too small or too large, or memory that isn't aligned. */
static Error choose_stack(const void *memory, size_t asked, size_t *stack)
{
    if (asked == 0 && !memory)
        asked = PROGRAM_STACK_SIZE;
    else if (asked < THREAD_STACK_LEAST || asked > THREAD_STACK_MOST)
        return ERROR_BAD_REQUEST;
    if (memory) {
        *stack = asked;
        return asked % STACK_ALIGNMENT == 0 && (uintptr_t)memory % STACK_ALIGNMENT == 0 ? OK : ERROR_BAD_REQUEST;
    }
    *stack = THREAD_STACK_LEAST;
    while (*stack < asked)
        *stack *= 2;
    return OK;
}

/* To be freed with mem_free. */
static char *copy_thread_name(ProcessThread *thread, const char *name, Error *error)
{
    char *copy = copy_text_in(thread, name, PROCESS_NAME_SIZE, error);

    if (copy && !utf8_valid(copy, strlen(copy))) {
        mem_free(copy);
        copy = NULL;
        *error = ERROR_BAD_REQUEST;
    }
    return copy;
}

long call_thread_start(ProcessThread *thread, const long args[6])
{
    const char *from = (const char *)args[0];
    int *number = (int *)args[4]; /* which stays the program's until the end of the call */
    char *name = NULL;
    NewThread new = { .name = thread->process->name, .run = (void (*)(void *))args[1],
                      .data = (void *)args[2], .memory = (void *)args[5] };

    if (number && !process_memory_ok(thread, number, sizeof *number, true))
        return 0;
    Error e = choose_stack(new.memory, (size_t)args[3], &new.stack);
    if (e == OK && new.memory && !process_memory_ok(thread, new.memory, new.stack, true))
        return 0;
    if (e == OK && from)
        new.name = name = copy_thread_name(thread, from, &e);
    if (e == OK && !new.run)
        e = ERROR_BAD_REQUEST;
    if (e == OK)
        e = process_thread_start(thread->process, &new, number);
    mem_free(name);
    return e;
}

long call_thread_number(ProcessThread *thread, const long args[6])
{
    (void)args;
    return thread->number;
}

long call_process_on_signal(ProcessThread *thread, const long args[6])
{
    if (thread->number != 1)
        return ERROR_BAD_REQUEST;
    return process_set_on_signal(thread->process, (void (*)(void))args[0]);
}

long call_process_register(ProcessThread *thread, const long args[6])
{
    Error e;
    char *name = copy_text_in(thread, (const char *)args[0], REGISTERED_SIZE, &e);

    if (!name)
        return e == ERROR_BAD_REQUEST ? ERROR_FILE_BAD_NAME : e;
    e = process_names_add(thread->process->number, name);
    mem_free(name);
    return e;
}

long call_get_inherited(ProcessThread *thread, const long args[6])
{
    HandleType type = (HandleType)args[0];
    long *to = (long *)args[2], handle = 0;
    Error e;

    char *label = copy_text_in(thread, (const char *)args[1], INHERITED_LABEL_SIZE, &e);
    if (!label)
        e = e == ERROR_BAD_REQUEST ? ERROR_NOT_FOUND : e; /* longer than any label */
    else if (type != HANDLE_STREAM && type != HANDLE_BLOCK && type != HANDLE_DATABASE)
        e = ERROR_BAD_REQUEST;
    else
        e = inherited_find(thread->process, label, type, &handle);
    mem_free(label);
    copy_out(thread, to, &handle, sizeof handle);
    return e;
}

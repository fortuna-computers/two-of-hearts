/* The PC's calls for waiting, saving, starting programs, and copying files. What each does:
 * kernel/process/calls-kernel.h and kernel/process.h */
#include <assert.h>

#include "link-calls.h"
#include "platform.h"
#include "process.h"

/* ---- For anything that is open ---- */

static_assert(LINK_RESULTS_MAX >= 8 + WAIT_MOST * 8, "the results of a wait must fit");

/* The two lists have the same size, at most WAIT_MOST. */
static bool fill_waits(Wait *waits, const LinkValue *handles, const LinkValue *wanted)
{
    for (size_t i = 0; i < handles->numbers.count; i++) {
        int64_t handle = handles->numbers.at[i], wants = wanted->numbers.at[i];

        if ((long)handle != handle || (wants != WAIT_READ && wants != WAIT_WRITE))
            return false;
        waits[i] = (Wait){ .handle = (Handle *)(long)handle, .wanted = (WaitFor)wants };
    }
    return true;
}

Error run_res_wait(const LinkCall *c)
{
    const LinkValue *a = c->arguments;
    size_t count = a[0].numbers.count;
    int64_t *ready = (int64_t *)(c->data + 4); /* as data is 4 bytes after a multiple of 8 */
    Wait waits[WAIT_MOST];

    if (count != a[1].numbers.count || count > WAIT_MOST || !fill_waits(waits, &a[0], &a[1]))
        return ERROR_BAD_REQUEST;
    Error e = process_res_wait(c->process, waits, (int)count, (uint32_t)a[2].number);
    for (size_t i = 0; i < count; i++)
        ready[i] = waits[i].ready;
    c->results[0].numbers.at = ready;
    c->results[0].numbers.count = count;
    return e;
}

Error run_res_flush(const LinkCall *c)
{
    int bad_line;
    Error e = process_res_flush(c->process, link_call_handle(c), &bad_line);

    c->results[0].number = bad_line;
    return e;
}

/* ---- Programs ---- */

/* The list ends with NULL. Returns what comes after it. */
static const char **copy_texts(const char **to, const LinkValue *list)
{
    for (size_t i = 0; i < list->texts.count; i++)
        *to++ = list->texts.at[i];
    *to++ = NULL;
    return to;
}

static bool fill_resources(InheritedResource *resources, const LinkValue *labels, const LinkValue *handles)
{
    for (size_t i = 0; i < labels->texts.count; i++) {
        int64_t handle = handles->numbers.at[i];

        if ((long)handle != handle)
            return false;
        resources[i] = (InheritedResource){ labels->texts.at[i], (Handle *)(long)handle };
    }
    return true;
}

Error run_process_start(const LinkCall *c)
{
    const LinkValue *a = c->arguments, *args = &a[1], *env = &a[2], *labels = &a[4], *handles = &a[5];
    size_t count = labels->texts.count, texts = args->texts.count + 1 + env->texts.count + 1;
    int number = 0;
    Error e = ERROR_BAD_REQUEST;

    if (count != handles->numbers.count)
        return ERROR_BAD_REQUEST;
    InheritedResource *resources = mem_alloc(count * sizeof *resources + texts * sizeof(char *));
    if (!resources)
        return ERROR_NO_MEMORY;
    const char **args_copy = (const char **)(resources + count), **env_copy = copy_texts(args_copy, args);
    copy_texts(env_copy, env);
    if (fill_resources(resources, labels, handles))
        e = process_start_from(process_number(c->process),
                               &(ProcessDescription){ .path = a[0].text, .args = args_copy, .env = env_copy,
                                                      .folder = a[3].text[0] ? a[3].text : NULL,
                                                      .resources = resources, .resource_count = (int)count,
                                                      .ends_with_parent = a[6].number },
                               &number);
    mem_free(resources);
    c->results[0].number = number;
    return e;
}

/* ---- Files ---- */

Error run_file_copy(const LinkCall *c)
{
    const LinkValue *a = c->arguments;

    return process_file_copy(c->process, a[0].text, a[1].text, a[2].number);
}

Error run_file_move(const LinkCall *c)
{
    const LinkValue *a = c->arguments;

    return process_file_move(c->process, a[0].text, a[1].text, a[2].number);
}

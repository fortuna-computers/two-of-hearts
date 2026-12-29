#include "inherited.h"

#include <string.h>

#include "process_internal.h"
#include "utilities/utf8.h"

/* ---- While a program starts ---- */

/* That it isn't among those already held, too. */
static bool label_ok(const HeldResources *held, const char *label)
{
    size_t length = label ? strlen(label) : 0;

    if (length == 0 || length >= INHERITED_LABEL_SIZE || !utf8_valid(label, length))
        return false;
    for (int i = 0; i < held->count; i++)
        if (strcmp(held->list[i].label, label) == 0)
            return false;
    return true;
}

Error resources_hold(HeldResources *held, int parent, const InheritedResource *resources, int count)
{
    Error e = OK;

    *held = (HeldResources){ 0 };
    if (count == 0)
        return OK;
    if (count < 0 || count > INHERITED_MOST || !resources || parent == 0)
        return ERROR_BAD_REQUEST;
    held->parent = process_use(parent);
    if (!held->parent)
        return ERROR_STOPPED;
    held->list = mem_alloc((size_t)count * sizeof *held->list);
    if (!held->list)
        e = ERROR_NO_MEMORY;
    for (int i = 0; i < count && e == OK; i++) {
        const InheritedResource *r = &resources[i];
        Shared *shared = label_ok(held, r->label) ? handle_share(held->parent, (long)r->open) : NULL;

        if (shared)
            held->list[held->count++] = (HeldResource){ .label = r->label, .shared = shared };
        else
            e = ERROR_BAD_REQUEST;
    }
    if (e != OK)
        resources_let_go(held);
    return e;
}

void resources_let_go(HeldResources *held)
{
    if (!held->parent)
        return;
    for (int i = 0; i < held->count; i++)
        shared_leave(held->parent, held->list[i].shared);
    mem_free(held->list);
    process_leave(held->parent);
}

/* ---- In the new program ---- */

bool inherited_give(const HeldResources *held, Process *to)
{
    InheritedList *inherited = &to->inherited;

    if (!held || held->count == 0)
        return true;
    inherited->list = mem_alloc((size_t)held->count * sizeof *inherited->list);
    if (!inherited->list)
        return false;
    for (int i = 0; i < held->count; i++) {
        Inherited *one = &inherited->list[i];

        if (!handle_inherit(to, held->list[i].shared, &one->handle))
            return false;
        strcpy(one->label, held->list[i].label);
        inherited->count++;
    }
    return true;
}

Error inherited_find(Process *process, const char *label, HandleType type, long *handle)
{
    const InheritedList *inherited = &process->inherited;
    HandleType its_type;
    int i = 0;

    while (i < inherited->count && strcmp(inherited->list[i].label, label) != 0)
        i++;
    if (i == inherited->count ||
        !handle_still_inherited(process, inherited->list[i].handle, &its_type))
        return ERROR_NOT_FOUND;
    if (its_type != type)
        return ERROR_WRONG_TYPE;
    *handle = inherited->list[i].handle;
    return OK;
}

void inherited_free(InheritedList *inherited)
{
    mem_free(inherited->list);
}

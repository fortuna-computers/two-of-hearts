/* What a program inherits: what its parent has open, each with a label. Only for this folder. */
#ifndef INHERITED_H
#define INHERITED_H

#include "handles.h"
#include "process-start.h"

/* ---- While a program starts: users of their own, so the parent may close its handles ---- */

typedef struct {
    const char *label; /* that of the description */
    Shared *shared;
} HeldResource;

typedef struct {
    Process *parent; /* also held. NULL: there are no resources */
    HeldResource *list;
    int count;
} HeldResources;

/* The descriptions must stay until resources_let_go, which is only for after OK. ERROR_BAD_REQUEST: a wrong
 * count, handle or label, or a label twice; ERROR_STOPPED: the parent has ended. */
Error resources_hold(HeldResources *held, int parent, const InheritedResource *resources, int count);
void resources_let_go(HeldResources *held);

/* ---- In the new program ---- */

typedef struct {
    char label[INHERITED_LABEL_SIZE];
    long handle;
} Inherited;

typedef struct {
    Inherited *list;
    int count;
} InheritedList;

/* Before the program runs. held can be NULL. False: no memory; the handles that it has already got must
 * then be closed. */
bool inherited_give(const HeldResources *held, Process *to);

/* The same handle each time. ERROR_NOT_FOUND: also if the program has closed it. ERROR_WRONG_TYPE. */
Error inherited_find(Process *process, const char *label, HandleType type, long *handle);

void inherited_free(InheritedList *inherited);

#endif

/* posix.1: what base2h doesn't know of the children: their groups, and why they stopped. */
#include "signals.h"
#include "start.h"

#include <stdlib.h>

#define INVENTED_FIRST 1000000000 /* the kernel's numbers never come so far */

struct ChildRecord {
    ChildRecord *next;
    int number;
    pid_t group;
    int signal;       /* the last one that this program sent it and that ends a program; 0: none */
    int pause_signal; /* the same of those that pause */
    bool in_foreground;
    bool ended; /* it never was a program */
    int result;
};

static volatile int lock[1];
static ChildRecord *children;

/* ---- With the lock ---- */

static ChildRecord *find(int number)
{
    ChildRecord *child = children;

    while (child && child->number != number)
        child = child->next;
    return child;
}

static ChildRecord *take_out(int number)
{
    for (ChildRecord **at = &children; *at; at = &(*at)->next)
        if ((*at)->number == number) {
            ChildRecord *child = *at;

            *at = child->next;
            return child;
        }
    return NULL;
}

static void add(ChildRecord *child)
{
    child->next = children;
    children = child;
}

/* ---- */

ChildRecord *child_prepare(void)
{
    return calloc(1, sizeof(ChildRecord));
}

void child_give_up(ChildRecord *child)
{
    free(child);
}

void child_add(ChildRecord *child, int number, pid_t group, bool in_foreground)
{
    child->number = number;
    child->group = group;
    child->in_foreground = in_foreground;
    __lock(lock);
    add(child);
    __unlock(lock);
}

int child_add_ended(ChildRecord *child, pid_t group, int result)
{
    static int invented;

    child->ended = true;
    child->result = result;
    __lock(lock);

    const int number = INVENTED_FIRST + invented++;

    child->number = number;
    child->group = group ? group : number;
    add(child);
    __unlock(lock);
    return number;
}

bool child_group(int number, pid_t *group)
{
    __lock(lock);

    const ChildRecord *child = find(number);

    if (child)
        *group = child->group;
    __unlock(lock);
    return child != NULL;
}

bool child_set_group(int number, pid_t group)
{
    bool changes = false, leaves = false;

    __lock(lock);

    ChildRecord *child = find(number);
    const bool was_found = child;

    if (child) {
        changes = child->group != group;
        leaves = changes && child->in_foreground;
        child->group = group;
        if (leaves)
            child->in_foreground = false;
    }
    __unlock(lock);
    if (leaves) /* Ctrl-C was for the group that it was in */
        foreground_remove(number);
    if (changes && foreground_add(number, group)) {
        __lock(lock);
        child = find(number);
        if (child)
            child->in_foreground = true;
        __unlock(lock);
    }
    return was_found;
}

void children_in_front(pid_t group)
{
    __lock(lock);
    for (ChildRecord *child = children; child; child = child->next)
        child->in_foreground = child->group == group;
    __unlock(lock);
}

int child_of_group(pid_t group, int after)
{
    int found = 0;

    __lock(lock);
    for (const ChildRecord *child = children; child; child = child->next)
        if (child->group == group && child->number > after && (!found || child->number < found))
            found = child->number;
    __unlock(lock);
    return found;
}

int child_take_ended(int number, int *result)
{
    int taken = 0;

    __lock(lock);

    ChildRecord *child = children;

    while (child && !(child->ended && (number == ANY_CHILD || child->number == number)))
        child = child->next;
    if (child) {
        taken = child->number;
        *result = child->result;
        take_out(taken);
    }
    __unlock(lock);
    free(child);
    return taken;
}

void child_sent(int number, int signal)
{
    __lock(lock);

    ChildRecord *child = find(number);

    if (child && signal_default(signal) == SIGNAL_ENDS)
        child->signal = signal;
    else if (child && signal_default(signal) == SIGNAL_PAUSES)
        child->pause_signal = signal;
    __unlock(lock);
}

int child_pause_signal(int number)
{
    __lock(lock);

    const ChildRecord *child = find(number);
    const int signal = child && child->pause_signal ? child->pause_signal : SIGTSTP;

    __unlock(lock);
    return signal;
}

int child_stop_signal(int number)
{
    int signal = SIGTERM;

    __lock(lock);

    const ChildRecord *child = find(number);

    if (child && child->signal)
        signal = child->signal;
    else if (child && child->in_foreground)
        signal = SIGINT;
    __unlock(lock);
    return signal;
}

void child_forget(int number)
{
    __lock(lock);

    ChildRecord *child = take_out(number);

    __unlock(lock);
    if (child && child->in_foreground)
        foreground_remove(number);
    free(child);
}

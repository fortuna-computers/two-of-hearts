/* posix.1: what a new program gets, and its start. All ways to start one end here. */
#include "signals.h"
#include "start.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../base2h/log.h"
#include "../base2h/process.h"
#include "../base2h/program.h"
#include "calls.h"

#define PARENTS_GROUP (-1)
#define PARENTS_PRIORITY INT_MAX

/* Of the one thread that has the copy of the descriptors. */
static volatile int busy_thread; /* 0: none */
static char *parents_folder;
static pid_t new_group;
static int new_priority;

bool in_new_program(void)
{
    return busy_thread && busy_thread == thread_number();
}

int new_program_begin(void)
{
    signals_hold(); /* their functions are the parent's: they must not see the copy */
    if (descriptors_begin_copy() < 0) { /* waits for the other threads */
        const int error = errno;

        signals_release();
        return error;
    }
    parents_folder = strdup(b2h_program_folder());
    if (!parents_folder) {
        descriptors_end_copy();
        signals_release();
        return ENOMEM;
    }
    new_group = PARENTS_GROUP;
    new_priority = PARENTS_PRIORITY;
    busy_thread = thread_number();
    return 0;
}

void new_program_end(void)
{
    if (strcmp(b2h_program_folder(), parents_folder) != 0 && b2h_program_set_folder(parents_folder) != OK)
        b2h_log("the current folder was removed while another program was started, so it is now another one");
    free(parents_folder);
    parents_folder = NULL;
    busy_thread = 0;
    descriptors_end_copy();
    signals_release();
}

void new_program_set_group(pid_t group)
{
    new_group = group;
}

pid_t new_program_group(void)
{
    return new_group == PARENTS_GROUP ? own_group() : new_group;
}

void new_program_set_priority(int nice)
{
    new_priority = nice > 0 ? 10 : nice < 0 ? -10 : 0;
}

int new_program_priority(int *nice)
{
    if (new_priority == PARENTS_PRIORITY)
        return read_priority(getpid(), nice);
    *nice = new_priority;
    return 0;
}

int new_program_folder_check(void)
{
    return in_new_program() && !res2h_exists(parents_folder) ? ENOENT : 0;
}

/* ---- What it inherits ---- */

typedef char Label[sizeof "output"]; /* or a number up to 1023 */

/* Both are of malloc, also after an error; NULL if there is nothing. */
static int list_given(InheritedResource **list, Label **labels, int *count)
{
    static const char *const standard[] = { "input", "output", "error" };
    Stream *stream;
    int most = 0;

    *list = NULL;
    *labels = NULL;
    *count = 0;
    if (descriptors_ask_all() < 0)
        return ENOMEM;
    for (int i = 0; (i = descriptor_next_given(i, &stream)) >= 0; i++)
        most++;
    if (most == 0)
        return 0;
    *list = malloc((size_t)most * sizeof **list);
    *labels = malloc((size_t)most * sizeof **labels);
    if (!*list || !*labels)
        return ENOMEM;
    /* Another thread may have opened or closed some meanwhile. */
    for (int i = 0; *count < most && (i = descriptor_next_given(i, &stream)) >= 0; i++) {
        char *label = (*labels)[*count];

        if (i < 3)
            strcpy(label, standard[i]);
        else
            snprintf(label, sizeof **labels, "%d", i);
        (*list)[(*count)++] = (InheritedResource){ label, HANDLE(stream) };
    }
    return 0;
}

/* ---- Starting ---- */

/* number NULL: this program turns into it. */
static Error launch(char *const *env, const ProgramFile *file, const InheritedResource *given, int count,
                    int *number)
{
    const ProcessDescription program = {
        .path = file->path,
        .args = file->args,
        .env = (const char **)env,
        .folder = b2h_program_folder(),
        .resources = given,
        .resource_count = count,
    };

    return number ? process_start(&program, number) : process_replace(&program);
}

static int find_and_launch(const StartPlan *plan, int *number)
{
    InheritedResource *given = NULL;
    Label *labels = NULL;
    char **made = NULL;
    ProgramFile file;
    int count = 0, error = find_program_file(plan, &file);

    if (!error)
        error = list_given(&given, &labels, &count);
    if (!error)
        error = inherit_variables(plan, &made);
    if (!error) {
        char *const *env = made ? made : plan->env;
        Error e = launch(env, &file, given, count, number);

        if (e == ERROR_NOT_A_PROGRAM && plan->shell_for_text) {
            error = give_to_shell(&file);
            if (!error)
                e = launch(env, &file, given, count, number);
        }
        if (!error)
            error = error_to_errno(e);
    }
    free(given);
    free(labels);
    free(made);
    free_program_file(&file);
    return error;
}

int start_program(const StartPlan *plan, int *number)
{
    ChildRecord *child = child_prepare();

    if (!child)
        return ENOMEM;

    StartPriority priority;

    inherit_priority_begin(&priority);

    const int error = find_and_launch(plan, number);

    inherit_priority_end(&priority, error ? 0 : *number);
    if (error) {
        child_give_up(child);
        return error;
    }

    const pid_t group = new_group == 0 ? *number : new_program_group();

    /* base2h last: only from then on can another thread hear of its end. */
    child_add(child, *number, group, foreground_add(*number, group));
    if (b2h_process_add_child(*number) != OK) {
        b2h_process_end(*number);
        child_forget(*number);
        return ENOMEM;
    }
    return 0;
}

int replace_program(const StartPlan *plan)
{
    return find_and_launch(plan, NULL);
}

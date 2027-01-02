/* posix.1: posix_spawn, with what is done to the descriptors of the new program. */
#include <fcntl.h>
#include <sched.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "start.h"

/* ---- What is done to the descriptors, and the current folder ---- */

typedef struct Action Action;

struct Action {
    Action *next;
    enum { OPEN, CLOSE, DUP2, CHDIR, FCHDIR } type;
    int number, from;
    int flags;
    mode_t mode;
    char path[];
};

PUBLIC int posix_spawn_file_actions_init(posix_spawn_file_actions_t *actions)
{
    *actions = (posix_spawn_file_actions_t){ 0 };
    return 0;
}

PUBLIC int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *actions)
{
    for (Action *action = actions->__actions, *next; action; action = next) {
        next = action->next;
        free(action);
    }
    actions->__actions = NULL;
    return 0;
}

/* They are done in the order in which they came. */
static int add(posix_spawn_file_actions_t *actions, const Action *what, const char *path)
{
    if (what->number < 0 || what->number >= DESCRIPTORS_MOST || what->from < 0 || what->from >= DESCRIPTORS_MOST)
        return EBADF;

    Action *action = malloc(sizeof *action + strlen(path) + 1), *last = actions->__actions;

    if (!action)
        return ENOMEM;
    *action = *what;
    strcpy(action->path, path);
    while (last && last->next)
        last = last->next;
    if (last)
        last->next = action;
    else
        actions->__actions = action;
    return 0;
}

PUBLIC int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *restrict actions, int number,
                                            const char *restrict path, int flags, mode_t mode)
{
    return add(actions, &(Action){ .type = OPEN, .number = number, .flags = flags, .mode = mode }, path);
}

PUBLIC int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *actions, int number)
{
    return add(actions, &(Action){ .type = CLOSE, .number = number }, "");
}

PUBLIC int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *actions, int from, int to)
{
    return add(actions, &(Action){ .type = DUP2, .number = to, .from = from }, "");
}

PUBLIC int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *restrict actions,
                                                const char *restrict path)
{
    return add(actions, &(Action){ .type = CHDIR }, path);
}

PUBLIC int posix_spawn_file_actions_addfchdir_np(posix_spawn_file_actions_t *actions, int number)
{
    return add(actions, &(Action){ .type = FCHDIR, .number = number }, "");
}

/* false, and errno. */
static bool act(const Action *action)
{
    switch (action->type) {
    case OPEN: {
        close(action->number); /* first, as in Linux: its number may be the only free one */

        const int opened = open(action->path, action->flags, action->mode);

        return opened >= 0 && descriptor_replace(opened, action->number) >= 0;
    }
    case CLOSE: close(action->number); return true; /* also if it isn't open */
    case DUP2:
        if (action->from == action->number) /* as POSIX says, unlike dup2: the program gets it */
            return fcntl(action->number, F_SETFD, 0) == 0;
        return dup2(action->from, action->number) >= 0;
    case CHDIR: return chdir(action->path) == 0;
    case FCHDIR: return fchdir(action->number) == 0;
    }
    return false;
}

/* ---- The attributes. Most are only kept, and given back ---- */

#define KNOWN_FLAGS                                                                                          \
    (POSIX_SPAWN_RESETIDS | POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK |         \
     POSIX_SPAWN_SETSCHEDPARAM | POSIX_SPAWN_SETSCHEDULER | POSIX_SPAWN_USEVFORK | POSIX_SPAWN_SETSID)

PUBLIC int posix_spawnattr_init(posix_spawnattr_t *attributes)
{
    *attributes = (posix_spawnattr_t){ 0 };
    return 0;
}

PUBLIC int posix_spawnattr_destroy(posix_spawnattr_t *attributes)
{
    (void)attributes;
    return 0;
}

PUBLIC int posix_spawnattr_setflags(posix_spawnattr_t *attributes, short flags)
{
    if (flags & ~KNOWN_FLAGS)
        return EINVAL;
    attributes->__flags = flags;
    return 0;
}

PUBLIC int posix_spawnattr_getflags(const posix_spawnattr_t *restrict attributes, short *restrict flags)
{
    *flags = (short)attributes->__flags;
    return 0;
}

PUBLIC int posix_spawnattr_setpgroup(posix_spawnattr_t *attributes, pid_t group)
{
    attributes->__pgrp = group;
    return 0;
}

PUBLIC int posix_spawnattr_getpgroup(const posix_spawnattr_t *restrict attributes, pid_t *restrict group)
{
    *group = attributes->__pgrp;
    return 0;
}

PUBLIC int posix_spawnattr_setsigmask(posix_spawnattr_t *restrict attributes, const sigset_t *restrict mask)
{
    attributes->__mask = *mask;
    return 0;
}

PUBLIC int posix_spawnattr_getsigmask(const posix_spawnattr_t *restrict attributes, sigset_t *restrict mask)
{
    *mask = attributes->__mask;
    return 0;
}

PUBLIC int posix_spawnattr_setsigdefault(posix_spawnattr_t *restrict attributes, const sigset_t *restrict signals)
{
    attributes->__def = *signals;
    return 0;
}

PUBLIC int posix_spawnattr_getsigdefault(const posix_spawnattr_t *restrict attributes, sigset_t *restrict signals)
{
    *signals = attributes->__def;
    return 0;
}

PUBLIC int posix_spawnattr_setschedparam(posix_spawnattr_t *restrict attributes,
                                         const struct sched_param *restrict values)
{
    attributes->__prio = values->sched_priority;
    return 0;
}

PUBLIC int posix_spawnattr_getschedparam(const posix_spawnattr_t *restrict attributes,
                                         struct sched_param *restrict values)
{
    *values = (struct sched_param){ .sched_priority = attributes->__prio };
    return 0;
}

PUBLIC int posix_spawnattr_setschedpolicy(posix_spawnattr_t *attributes, int policy)
{
    attributes->__pol = policy;
    return 0;
}

PUBLIC int posix_spawnattr_getschedpolicy(const posix_spawnattr_t *restrict attributes, int *restrict policy)
{
    *policy = attributes->__pol;
    return 0;
}

/* ---- Starting ---- */

static int choose_group(const posix_spawnattr_t *attributes)
{
    const int flags = attributes ? attributes->__flags : 0;

    if (flags & POSIX_SPAWN_SETSID)
        new_program_set_group(0);
    if (!(flags & POSIX_SPAWN_SETPGROUP))
        return 0;

    const int error = check_group(attributes->__pgrp);

    if (!error)
        new_program_set_group(attributes->__pgrp);
    return error;
}

/* by_name: as posix_spawnp. The name is looked for after the actions, which may change the folder. */
static int spawn(pid_t *child, const char *name, bool by_name, const posix_spawn_file_actions_t *actions,
                 const posix_spawnattr_t *attributes, char *const *args, char *const *env)
{
    const bool resets = attributes && attributes->__flags & POSIX_SPAWN_SETSIGDEF;
    char *found = NULL;
    int number, error = new_program_begin();

    if (error)
        return error;
    error = choose_group(attributes);
    for (const Action *action = actions ? actions->__actions : NULL; action && !error; action = action->next)
        if (!act(action))
            error = errno;
    if (!error && by_name)
        error = find_by_name(name, &found);
    if (!error)
        error = start_program(&(StartPlan){ .path = found ? found : name, .args = args, .env = env,
                                            .shell_for_text = by_name,
                                            .default_signals = resets ? signal_bits(&attributes->__def) : 0 },
                              &number);
    free(found);
    new_program_end();
    if (!error && child)
        *child = number;
    return error;
}

PUBLIC int posix_spawn(pid_t *restrict child, const char *restrict path, const posix_spawn_file_actions_t *actions,
                       const posix_spawnattr_t *restrict attributes, char *const *restrict args,
                       char *const *restrict env)
{
    return spawn(child, path, false, actions, attributes, args, env);
}

PUBLIC int posix_spawnp(pid_t *restrict child, const char *restrict name, const posix_spawn_file_actions_t *actions,
                        const posix_spawnattr_t *restrict attributes, char *const *restrict args,
                        char *const *restrict env)
{
    return spawn(child, name, true, actions, attributes, args, env);
}

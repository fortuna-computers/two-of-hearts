/* posix.1: groups of programs. The kernel has none, so each program knows only those that it made. */
#include "start.h"

#include <stdlib.h>
#include <unistd.h>

static pid_t group; /* 0: its own number */

pid_t own_group(void)
{
    return group ? group : getpid();
}

int check_group(pid_t wanted)
{
    if (wanted < 0)
        return EINVAL;
    return wanted == 0 || wanted == own_group() || wanted == getpid() || child_of_group(wanted, 0) ? 0 : EPERM;
}

PUBLIC pid_t getpgrp(void)
{
    if (!in_child_lines())
        return own_group();

    const pid_t wanted = new_program_group();

    return wanted ? wanted : getpid(); /* whose number isn't known yet, as with getpid */
}

PUBLIC pid_t getpgid(pid_t number)
{
    pid_t found;

    if (number == 0 || number == getpid())
        return getpgrp();
    return child_group(number, &found) ? found : failed(ESRCH);
}

PUBLIC int setpgid(pid_t number, pid_t wanted)
{
    const bool is_own = number == 0 || number == getpid();
    pid_t old;

    if (in_child_lines() && wanted == getpid())
        wanted = 0; /* the child's own, which getpid doesn't know */
    if (number < 0 || wanted < 0)
        return failed(EINVAL);
    if (!is_own && !child_group(number, &old))
        return failed(ESRCH);

    const int error = wanted == number ? 0 : check_group(wanted);

    if (error)
        return failed(error);
    if (!is_own)
        child_set_group(number, wanted ? wanted : number);
    else if (in_child_lines())
        new_program_set_group(wanted);
    else
        group = wanted;
    return 0;
}

PUBLIC pid_t setsid(void)
{
    return setpgid(0, 0) < 0 ? -1 : getpid();
}

/* A child is in the session of who started it, and nobody can tell if it has left. */
PUBLIC pid_t getsid(pid_t number)
{
    pid_t found;

    return number == 0 || number == getpid() || child_group(number, &found) ? getpid() : failed(ESRCH);
}

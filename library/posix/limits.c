/* posix.1: priorities, the limits of a program, and the processor time that it used: what /proc tells. */
#include "start.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/times.h>
#include <time.h>
#include <unistd.h>

#define STACK_BYTES (64 * 1024) /* of the main thread: the kernel's PROGRAM_STACK_SIZE */
#define TICKS 100               /* in a second: sysconf(_SC_CLK_TCK) */

/* ---- What /proc has ---- */

/* 0, or a number of <errno.h>. */
static int open_own(int number, const char *name, unsigned how, Database **database)
{
    char path[40];

    snprintf(path, sizeof path, "/proc/%d/%s", number, name);

    const Error e = res2h_db_open(path, how, database, NULL, FOREVER);

    return e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE ? ESRCH : error_to_errno(e);
}

/* Saves and closes. After an error nothing changes. */
static int close_changed(Database *database, Error e)
{
    if (e != OK)
        res2h_db_undo(database);

    const Error closed = res2h_db_close(database);

    if (e == OK)
        e = closed;
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_GONE ? ESRCH : error_to_errno(e);
}

/* ---- Priorities: the kernel has three ---- */

typedef struct {
    const char *name;
    int nice;
} Priority;

static const Priority priorities[] = { { "high", -10 }, { "normal", 0 }, { "low", 10 } };

int read_priority(int number, int *nice)
{
    Database *settings;
    char name[16];
    const int error = open_own(number, "settings", OPEN_READ, &settings);

    if (error)
        return error;

    const Error e = res2h_db_get_text(settings, "priority", name, sizeof name, NULL);

    res2h_db_close(settings);
    if (e != OK)
        return e == ERROR_GONE ? ESRCH : error_to_errno(e);
    for (size_t i = 0; i < sizeof priorities / sizeof priorities[0]; i++)
        if (strcmp(priorities[i].name, name) == 0) {
            *nice = priorities[i].nice;
            return 0;
        }
    return EINVAL; /* the kernel has a new one */
}

int write_priority(int number, int nice)
{
    Database *settings;
    const int error = open_own(number, "settings", OPEN_WRITE, &settings);
    const Priority *priority = &priorities[nice < 0 ? 0 : nice == 0 ? 1 : 2];

    return error ? error : close_changed(settings, res2h_db_set_text(settings, "priority", priority->name));
}

static bool is_itself(id_t who)
{
    return who == 0 || who == (id_t)getpid();
}

/* In the lines of vfork's child, this program is the one to be started. */
static int get_one(id_t who, int *nice)
{
    if (is_itself(who) && in_child_lines())
        return new_program_priority(nice);
    return who > INT_MAX ? ESRCH : read_priority(who ? (int)who : getpid(), nice);
}

static int set_one(id_t who, int nice)
{
    if (is_itself(who) && in_child_lines()) {
        new_program_set_priority(nice);
        return 0;
    }
    return who > INT_MAX ? ESRCH : write_priority(who ? (int)who : getpid(), nice);
}

/* Those of a group that this program knows. The highest priority, as POSIX says. */
static int get_group(pid_t group, int *nice)
{
    int each, error = ESRCH;

    *nice = INT_MAX;
    if (group == getpgrp() && get_one(0, nice) == 0)
        error = 0;
    for (int number = 0; (number = child_of_group(group, number)) != 0;)
        if (read_priority(number, &each) == 0) {
            error = 0;
            if (each < *nice)
                *nice = each;
        }
    return error;
}

static int set_group(pid_t group, int nice)
{
    int error = group == getpgrp() ? set_one(0, nice) : ESRCH;

    for (int number = 0; (number = child_of_group(group, number)) != 0;) {
        const int each = write_priority(number, nice);

        if (each != ESRCH && (error == 0 || error == ESRCH)) /* the first error that isn't about one that has ended */
            error = each;
    }
    return error;
}

PUBLIC int getpriority(int which, id_t who)
{
    int nice = 0, error;

    switch (which) {
    case PRIO_PROCESS: error = get_one(who, &nice); break;
    case PRIO_PGRP: error = get_group(who ? (pid_t)who : getpgrp(), &nice); break;
    case PRIO_USER: error = who == 0 || who == OWNER ? get_one(0, &nice) : ESRCH; break;
    default: error = EINVAL;
    }
    return error ? failed(error) : nice;
}

PUBLIC int setpriority(int which, id_t who, int nice)
{
    int error;

    switch (which) {
    case PRIO_PROCESS: error = set_one(who, nice); break;
    case PRIO_PGRP: error = set_group(who ? (pid_t)who : getpgrp(), nice); break;
    case PRIO_USER: error = EPERM; break; /* never every program of the computer */
    default: error = EINVAL;
    }
    return error ? failed(error) : 0;
}

PUBLIC int nice(int more)
{
    int now;
    int error = get_one(0, &now);

    if (!error && more != 0) {
        /* Without an overflow, which the sum could have. */
        error = set_one(0, now + (more > PRIO_MAX * 2 ? PRIO_MAX * 2 : more < PRIO_MIN * 2 ? PRIO_MIN * 2 : more));
        if (!error)
            error = get_one(0, &now);
    }
    return error ? failed(error) : now;
}

/* ---- Limits ---- */

/* The kernel's `memory_limit`, where 0 is none. */
static int get_memory_limit(rlim_t *limit)
{
    Database *settings;
    int64_t bytes;
    const int error = open_own(getpid(), "settings", OPEN_READ, &settings);

    if (error)
        return error;

    const Error e = res2h_db_get_int(settings, "memory_limit", &bytes);

    res2h_db_close(settings);
    if (e == OK)
        *limit = bytes ? (rlim_t)bytes : RLIM_INFINITY;
    return error_to_errno(e);
}

static int set_memory_limit(rlim_t limit)
{
    Database *settings;
    const int64_t bytes = limit > INT64_MAX ? 0 : limit ? (int64_t)limit : 1;
    const int error = open_own(getpid(), "settings", OPEN_WRITE, &settings);

    return error ? error : close_changed(settings, res2h_db_set_int(settings, "memory_limit", bytes));
}

static bool is_of_memory(int which)
{
    return which == RLIMIT_AS || which == RLIMIT_DATA;
}

/* There is one limit, and not two: both are the same. */
PUBLIC int getrlimit(int which, struct rlimit *to)
{
    rlim_t limit = RLIM_INFINITY;
    int error = 0;

    if (which < 0 || which >= RLIMIT_NLIMITS)
        return failed(EINVAL);
    if (which == RLIMIT_NOFILE)
        limit = DESCRIPTORS_MOST;
    else if (which == RLIMIT_STACK)
        limit = STACK_BYTES;
    else if (is_of_memory(which))
        error = get_memory_limit(&limit);
    if (error)
        return failed(error);
    *to = (struct rlimit){ .rlim_cur = limit, .rlim_max = limit };
    return 0;
}

PUBLIC int setrlimit(int which, const struct rlimit *wanted)
{
    struct rlimit now;

    if (getrlimit(which, &now) < 0)
        return -1;
    if (wanted->rlim_cur > wanted->rlim_max)
        return failed(EINVAL);
    if (wanted->rlim_cur == now.rlim_cur && (is_of_memory(which) || wanted->rlim_max == now.rlim_max))
        return 0;
    /* In the lines of vfork's child it would be the limit of this program, and the new one wouldn't have it. */
    if (!is_of_memory(which) || in_child_lines())
        return failed(EPERM);

    const int error = set_memory_limit(wanted->rlim_cur);

    return error ? failed(error) : 0;
}

/* ---- Processor time ---- */

/* 0 if it isn't known. */
static int64_t used_ms(void)
{
    Database *info;
    int64_t ms = 0;

    if (open_own(getpid(), "info", OPEN_READ, &info))
        return 0;
    if (res2h_db_get_int(info, "cpu", &ms) != OK || ms < 0)
        ms = 0;
    res2h_db_close(info);
    return ms;
}

/* The kernel doesn't tell its own part from the program's, nor what the children used. */
PUBLIC int getrusage(int who, struct rusage *to)
{
    if (who != RUSAGE_SELF && who != RUSAGE_CHILDREN)
        return failed(EINVAL);

    const int64_t ms = who == RUSAGE_SELF ? used_ms() : 0;

    *to = (struct rusage){ .ru_utime = { .tv_sec = ms / 1000, .tv_usec = (suseconds_t)(ms % 1000) * 1000 } };
    return 0;
}

PUBLIC clock_t times(struct tms *to)
{
    struct timespec now;

    if (to)
        *to = (struct tms){ .tms_utime = (clock_t)(used_ms() * TICKS / 1000) };
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
        return -1;
    return (clock_t)(now.tv_sec * TICKS + now.tv_nsec / (1000000000 / TICKS));
}

/* Nobody counts. */
PUBLIC int getloadavg(double *loads, int count)
{
    (void)loads, (void)count;
    return -1;
}

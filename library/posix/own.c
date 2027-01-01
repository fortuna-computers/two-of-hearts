/* posix.1: the program itself: its numbers and its end. */
#include "start.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "gate.h"

PUBLIC pid_t getpid(void)
{
    return process_own()->number;
}

/* 0: the kernel started it. */
PUBLIC pid_t getppid(void)
{
    char path[32];
    Database *info;
    int64_t parent = 0;

    snprintf(path, sizeof path, "/proc/%d/info", process_own()->number);
    if (res2h_db_open(path, OPEN_READ, &info, NULL, 0) != OK)
        return 0;
    res2h_db_get_int(info, "parent", &parent);
    res2h_db_close(info);
    return (pid_t)parent;
}

PUBLIC _Noreturn void _exit(int result)
{
    if (in_child_lines())
        exit_child_lines(result);
    _Exit(result);
}

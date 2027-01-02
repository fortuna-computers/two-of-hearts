/* posix.1: a command given to /bin/sh. */
#include <fcntl.h>
#include <paths.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "start.h"

#define SHELL_MISSING (127 << 8) /* as if it had run, and hadn't found the command */

static int start_shell(pid_t *child, const char *command, const posix_spawn_file_actions_t *actions)
{
    char *const args[] = { "sh", "-c", (char *)command, NULL };

    return posix_spawn(child, _PATH_BSHELL, actions, NULL, args, environ);
}

static int wait_for(pid_t child)
{
    int status;
    pid_t found;

    do
        found = waitpid(child, &status, 0);
    while (found < 0 && errno == EINTR);
    return found < 0 ? -1 : status;
}

static void end_child(void *child)
{
    kill(*(pid_t *)child, SIGKILL);
    wait_for(*(pid_t *)child);
}

PUBLIC int system(const char *command)
{
    pid_t child;

    if (!command)
        return access(_PATH_BSHELL, X_OK) == 0;

    const int error = start_shell(&child, command, NULL);

    if (error == ENOMEM || error == EINVAL) /* not about the shell */
        return failed(error);
    if (error)
        return SHELL_MISSING;

    int status;

    pthread_cleanup_push(end_child, &child); /* if the thread is cancelled */
    status = wait_for(child);
    pthread_cleanup_pop(0);
    return status;
}

/* ---- popen ---- */

typedef struct Opened Opened;

struct Opened {
    Opened *next;
    FILE *file;
    pid_t child;
};

static volatile int lock[1];
static Opened *all_opened;

/* "r" or "w", and "e", which changes nothing: our end is never for other programs. */
static bool is_mode(const char *mode)
{
    return (*mode == 'r' || *mode == 'w') && (!mode[1] || strcmp(mode + 1, "e") == 0);
}

/* The shell, with its end of the pipe as its input or output. 0, or a number of <errno.h>. */
static int start_with_pipe(pid_t *child, const char *command, int its_end, int its_number)
{
    posix_spawn_file_actions_t actions;

    posix_spawn_file_actions_init(&actions);

    int error = posix_spawn_file_actions_adddup2(&actions, its_end, its_number);

    if (!error)
        error = start_shell(child, command, &actions);
    posix_spawn_file_actions_destroy(&actions);
    return error;
}

PUBLIC FILE *popen(const char *command, const char *mode)
{
    const int ours = *mode == 'r' ? 0 : 1; /* of the pipe, and the shell has the other */
    Opened *opened = NULL;
    int ends[2];

    if (!is_mode(mode)) {
        errno = EINVAL;
        return NULL;
    }
    if (pipe2(ends, O_CLOEXEC) < 0)
        return NULL;

    FILE *file = fdopen(ends[ours], mode);
    int error = errno;

    if (file) {
        opened = malloc(sizeof *opened);
        error = opened ? start_with_pipe(&opened->child, command, ends[!ours], !ours) : ENOMEM;
    }
    descriptor_close(ends[!ours]); /* close may end the thread */
    if (!file || error) {
        if (file)
            fclose(file);
        else
            descriptor_close(ends[ours]);
        free(opened);
        errno = error;
        return NULL;
    }
    opened->file = file;
    __lock(lock);
    opened->next = all_opened;
    all_opened = opened;
    __unlock(lock);
    return file;
}

/* 0: popen didn't give it. */
static pid_t take_child(FILE *file)
{
    Opened *found = NULL;
    pid_t child = 0;

    __lock(lock);
    for (Opened **at = &all_opened; *at; at = &(*at)->next)
        if ((*at)->file == file) {
            found = *at;
            child = found->child;
            *at = found->next;
            break;
        }
    __unlock(lock);
    free(found);
    return child;
}

PUBLIC int pclose(FILE *file)
{
    const pid_t child = take_child(file);

    if (!child)
        return failed(ECHILD);
    fclose(file);
    return wait_for(child);
}

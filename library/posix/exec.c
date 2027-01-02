/* posix.1: exec. In the lines of vfork's child it starts the child; elsewhere this program turns into the other. */
#include "start.h"

#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>

/* Returns only after an error: -1, and errno. found: of malloc, or NULL; freed in any case. */
static int execute(const StartPlan *plan, char *found)
{
    const bool is_child = in_child_lines();
    int number;
    const int error = is_child ? start_program(plan, &number) : replace_program(plan);

    free(found);
    if (error)
        return failed(error);
    leave_child_lines(number); /* replace_program didn't return */
}

PUBLIC int execve(const char *path, char *const args[], char *const env[])
{
    return execute(&(StartPlan){ .path = path, .args = args, .env = env }, NULL);
}

PUBLIC int execv(const char *path, char *const args[])
{
    return execve(path, args, environ);
}

/* What is open must still be at its path, from which it is started. */
PUBLIC int fexecve(int number, char *const args[], char *const env[])
{
    char path[FOLDER_PATH_SIZE];
    const int found = find_open(number, path);

    if (found < 0)
        return -1;
    return found ? execve(path, args, env) : failed(EACCES); /* a stream */
}

PUBLIC int execvpe(const char *name, char *const args[], char *const env[])
{
    char *path;
    const int error = find_by_name(name, &path);

    if (error)
        return failed(error);
    return execute(&(StartPlan){ .path = path, .args = args, .env = env, .shell_for_text = true }, path);
}

PUBLIC int execvp(const char *name, char *const args[])
{
    return execvpe(name, args, environ);
}

/* ---- With the arguments one by one, up to a NULL ---- */

/* `first` and those of `more`, which is moved after the NULL. */
static int count_args(const char *first, va_list *more)
{
    int count = 0;

    for (const char *arg = first; arg; arg = va_arg(*more, const char *))
        count++;
    return count;
}

/* to: room for them and the NULL. */
static void take_args(char **to, const char *first, va_list *more)
{
    for (const char *arg = first; arg; arg = va_arg(*more, const char *))
        *to++ = (char *)arg;
    *to = NULL;
}

/* The list is on the stack, where the child's lines leave nothing behind. */
#define ARGS_FROM(args, first)                        \
    va_list more_;                                    \
                                                      \
    va_start(more_, first);                           \
                                                      \
    const int count_ = count_args(first, &more_);     \
                                                      \
    va_end(more_);                                    \
                                                      \
    char *args[count_ + 1];                           \
                                                      \
    va_start(more_, first);                           \
    take_args(args, first, &more_)

PUBLIC int execl(const char *path, const char *first, ...)
{
    ARGS_FROM(args, first);
    va_end(more_);
    return execv(path, args);
}

PUBLIC int execlp(const char *name, const char *first, ...)
{
    ARGS_FROM(args, first);
    va_end(more_);
    return execvp(name, args);
}

PUBLIC int execle(const char *path, const char *first, ...)
{
    ARGS_FROM(args, first);

    char *const *env = va_arg(more_, char *const *);

    va_end(more_);
    return execve(path, args, env);
}

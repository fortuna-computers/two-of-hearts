/* The option --program: until there is a shell, the way to run a program. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log.h"
#include "pc.h"
#include "process.h"

static char name[32]; /* there is only one program of this option */

/* "dir/hello.prog" is the program "hello". */
static void set_name(const char *path)
{
    const char *slash = strrchr(path, '/');

    snprintf(name, sizeof name, "%s", slash ? slash + 1 : path);
    char *dot = strrchr(name, '.');
    if (dot && strcmp(dot, ".prog") == 0)
        *dot = '\0';
}

/* The whole file, to be freed with mem_free. NULL: reason says why. */
static void *read_file(const char *path, size_t *size, const char **reason)
{
    struct stat info;
    char *contents = NULL;
    size_t done = 0;
    int file = open(path, O_RDONLY | O_CLOEXEC);

    if (file < 0 || fstat(file, &info) != 0) {
        *reason = strerror(errno);
    } else if (!S_ISREG(info.st_mode)) {
        *reason = "not a file";
    } else if (!(contents = mem_alloc((size_t)info.st_size))) {
        *reason = "not enough memory";
    } else {
        while (done < (size_t)info.st_size) {
            ssize_t n = read(file, contents + done, (size_t)info.st_size - done);

            if (n == 0)
                break; /* it became shorter: the loader will say that it is cut */
            if (n > 0) {
                done += (size_t)n;
            } else if (errno != EINTR) {
                *reason = strerror(errno);
                mem_free(contents);
                contents = NULL;
                break;
            }
        }
    }
    if (file >= 0)
        close(file);
    *size = done;
    return contents;
}

static void log_end(int number, const ProcessEnd *end, void *arg)
{
    (void)arg;
    switch (end->reason) {
    case PROCESS_FINISHED:
        log_info("program", "%s (%d) finished, result %d", name, number, end->result);
        break;
    case PROCESS_STOPPED:
        log_info("program", "%s (%d) stopped", name, number);
        break;
    case PROCESS_CRASHED:
        break; /* already logged, with the reason */
    }
}

void start_program_file(const char *path)
{
    static const char *const reasons[] = {
        [CODE_NOT_A_PROGRAM] = "not a program",
        [CODE_OTHER_PLATFORM] = "compiled for another platform",
        [CODE_NO_LIBRARY] = "a library is missing, or something of one",
        [CODE_NO_MEMORY] = "not enough memory",
        [CODE_REFUSED] = "the computer is stopping",
        [CODE_TOO_MANY_ARGS] = "too many arguments",
    };
    const char *reason;
    size_t size;
    int number;
    void *file = read_file(path, &size, &reason);

    if (file) {
        set_name(path);
        CodeStatus status = process_start_file(name, file, size, NULL, log_end, NULL, &number);
        mem_free(file);
        if (status == CODE_OK)
            return;
        reason = reasons[status];
    }
    log_error("program", "cannot start %s: %s", path, reason);
}

/* For the tests of posix.1, each compiled twice: for the PC's own Linux, with its C library, where SAY prints each line,
 * and for us, where SAY compares it with that of Linux. The first difference goes to the log, and ends the program with
 * the line of the source. How they are built: the Makefile, "What those of POSIX compare with".
 *
 * A program begins with compare_begin and ends with compare_end. Nothing that changes from run to run may be in a
 * line. Started again by start_itself, it compares nothing. */
#ifndef POSIX_COMPARE_H
#define POSIX_COMPARE_H

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SAY(...) say(__LINE__, NULL, __VA_ARGS__)

/* Where we differ on purpose: we must say `ours`, and not what Linux does. A comment tells why. */
#define SAY_OURS(ours, ...) say(__LINE__, ours, __VA_ARGS__)

/* What a call gives: a line such as "close(3): -1 EBADF". One call in each, since C doesn't say which of several
 * arguments comes first. */
#define CALL(call) say(__LINE__, NULL, "%s: %s", #call, RESULT(call))
#define CALL_OURS(ours, call) say(__LINE__, #call ": " ours, "%s: %s", #call, RESULT(call))
#define RESULT(call) (errno = 0, result_text((long long)(call)))

/* Of what only one of the two has, or what has nothing to compare. */
#define MUST(condition)                       \
    do {                                      \
        if (!(condition))                     \
            give_up(__LINE__, #condition);    \
    } while (0)

__attribute__((format(printf, 3, 4))) static void say(int source_line, const char *ours, const char *format, ...);
static _Noreturn void give_up(int source_line, const char *text);

static const char *error_name(void)
{
    static char other[24];

    switch (errno) {
#define NAME(e) case e: return #e
    NAME(EPERM); NAME(ENOENT); NAME(EINTR); NAME(EIO); NAME(ENXIO); NAME(EBADF); NAME(EAGAIN); NAME(ENOMEM);
    NAME(EACCES); NAME(EBUSY); NAME(EEXIST); NAME(ENOTDIR); NAME(EISDIR); NAME(EINVAL); NAME(EMFILE); NAME(EFBIG);
    NAME(ENOSPC); NAME(ESPIPE); NAME(EROFS); NAME(EPIPE); NAME(ENAMETOOLONG); NAME(ENOTEMPTY); NAME(ELOOP);
    NAME(ENOTSUP); NAME(EFAULT); NAME(ERANGE); NAME(ESRCH); NAME(ECHILD); NAME(ENOEXEC); NAME(E2BIG);
    NAME(ENOTTY); NAME(EDEADLK); NAME(ETIMEDOUT); NAME(ENOSYS); NAME(EOVERFLOW); NAME(ECANCELED); NAME(EDOM);
    NAME(ENOTSOCK); NAME(EPROTOTYPE); NAME(ENOTCONN); NAME(EISCONN); NAME(EALREADY); NAME(EINPROGRESS); NAME(ECONNREFUSED);
    NAME(ECONNRESET); NAME(ECONNABORTED); NAME(EADDRINUSE); NAME(EADDRNOTAVAIL); NAME(EAFNOSUPPORT);
    NAME(EPROTONOSUPPORT); NAME(ENOPROTOOPT); NAME(EMSGSIZE); NAME(EDESTADDRREQ); NAME(ENETUNREACH); NAME(EHOSTUNREACH); NAME(ENOBUFS);
#undef NAME
    default: snprintf(other, sizeof other, "error %d", errno); return other;
    }
}

__attribute__((unused)) static const char *result_text(long long result)
{
    static char text[40];

    if (result == -1 && errno)
        snprintf(text, sizeof text, "-1 %s", error_name());
    else
        snprintf(text, sizeof text, "%lld", result);
    return text;
}

#ifdef ON_LINUX

#include <spawn.h>
#include <sys/wait.h>

static int report = -1;

static void say(int source_line, const char *ours, const char *format, ...)
{
    va_list values;

    (void)source_line;
    (void)ours;
    va_start(values, format);
    vdprintf(report, format, values);
    va_end(values);
    dprintf(report, "\n");
}

static _Noreturn void give_up(int source_line, const char *text)
{
    fprintf(stderr, "line %d: not %s (%s)\n", source_line, text, strerror(errno));
    exit(1);
}

/* Only 0, 1 and 2 are open then, and on /dev/null, as in our program without them. */
static void compare_start(void)
{
    close_range(3, ~0U, 0);
    report = fcntl(1, F_DUPFD_CLOEXEC, 900);

    int null = open("/dev/null", O_RDWR);

    MUST(report >= 0 && null == 3 && dup2(null, 0) == 0 && dup2(null, 1) == 1 && close(null) == 0);
}

static void compare_finish(void)
{
}

/* This program again, with these arguments, and `input` and `output` as 0 and 1. */
__attribute__((unused)) static int start_itself(const char *letter, const char *more, int input, int output)
{
    char *args[] = { "again", (char *)letter, (char *)more, NULL };
    posix_spawn_file_actions_t actions;
    pid_t child;

    MUST(posix_spawn_file_actions_init(&actions) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, input, 0) == 0);
    MUST(posix_spawn_file_actions_adddup2(&actions, output, 1) == 0);
    MUST(posix_spawn(&child, "/proc/self/exe", &actions, NULL, args, NULL) == 0);
    posix_spawn_file_actions_destroy(&actions);
    return child;
}

__attribute__((unused)) static int result_of_child(int child)
{
    int status;

    MUST(waitpid(child, &status, 0) == child && WIFEXITED(status));
    return WEXITSTATUS(status);
}

#else

#include "base2h/base2h.h"
#include "c/descriptors.h"
#include "res2h/res2h.h"

/* With linux_lines, which the program includes before this. */
static int said;

static void say(int source_line, const char *ours, const char *format, ...)
{
    const int count = sizeof linux_lines / sizeof linux_lines[0];
    const char *wanted = ours ? ours : said < count ? linux_lines[said] : "nothing more";
    char line[256], text[640];
    va_list values;

    said++;
    va_start(values, format);
    vsnprintf(line, sizeof line, format, values);
    va_end(values);
    if (strcmp(line, wanted) == 0)
        return;
    snprintf(text, sizeof text, "line %d: %s\n%s: %s", source_line, line, ours ? "it should be" : "Linux says", wanted);
    b2h_log(text);
    _exit(source_line);
}

static _Noreturn void give_up(int source_line, const char *text)
{
    char line[256];

    snprintf(line, sizeof line, "line %d: not %s (%s)", source_line, text, error_name());
    b2h_log(line);
    _exit(source_line);
}

static void compare_start(void)
{
}

static void compare_finish(void)
{
    MUST(said == sizeof linux_lines / sizeof linux_lines[0]);
}

/* ITSELF is where its file is. */
__attribute__((unused)) static int start_itself(const char *letter, const char *more, int input, int output)
{
    const char *args[] = { "again", letter, more, NULL };
    int child;

    MUST(b2h_process_start(ITSELF, args, descriptor_stream(input), descriptor_stream(output), NULL, &child) == OK);
    return child;
}

__attribute__((unused)) static int result_of_child(int child)
{
    B2hEnd end;

    MUST(b2h_process_wait(child, &end, 20000) == OK && end.how == B2H_FINISHED);
    return end.result;
}

#endif

static char compare_folder[40];

/* Goes into a new folder, which compare_end removes: the test leaves it empty. */
static void compare_begin(void)
{
    compare_start();
    snprintf(compare_folder, sizeof compare_folder, "/tmp/posix-%d", (int)getpid());
    MUST(mkdir(compare_folder, 0755) == 0 && chdir(compare_folder) == 0);
}

static int compare_end(void)
{
    MUST(chdir("/") == 0 && remove(compare_folder) == 0);
    compare_finish();
    return 0;
}

#endif

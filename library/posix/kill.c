/* posix.1: sending signals. What is no "stop", pause or end by force goes as a text with the signal's name:
 * doc/internals/posix.md, "Signals". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "signals.h"
#include "start.h"

#include "../base2h/process.h"
#include "../base2h/signal.h"
#include "calls.h"

/* A program whose `signals` is full has this long to read some. */
#define TRIES 100
#define TRY_AGAIN_MS 10

/* ---- Names ---- */

static const char names[][8] = {
    [SIGHUP] = "HUP",       [SIGINT] = "INT",   [SIGQUIT] = "QUIT",     [SIGILL] = "ILL",   [SIGTRAP] = "TRAP",
    [SIGABRT] = "ABRT",     [SIGBUS] = "BUS",   [SIGFPE] = "FPE",       [SIGKILL] = "KILL", [SIGUSR1] = "USR1",
    [SIGSEGV] = "SEGV",     [SIGUSR2] = "USR2", [SIGPIPE] = "PIPE",     [SIGALRM] = "ALRM", [SIGTERM] = "TERM",
    [SIGSTKFLT] = "STKFLT", [SIGCHLD] = "CHLD", [SIGCONT] = "CONT",     [SIGSTOP] = "STOP", [SIGTSTP] = "TSTP",
    [SIGTTIN] = "TTIN",     [SIGTTOU] = "TTOU", [SIGURG] = "URG",       [SIGXCPU] = "XCPU", [SIGXFSZ] = "XFSZ",
    [SIGVTALRM] = "VTALRM", [SIGPROF] = "PROF", [SIGWINCH] = "WINCH",   [SIGIO] = "IO",     [SIGPWR] = "PWR",
    [SIGSYS] = "SYS",
};

#define NAME_COUNT ((int)(sizeof names / sizeof names[0]))

void signal_name(int number, char name[SIGNAL_NAME_SIZE])
{
    if (number < NAME_COUNT)
        snprintf(name, SIGNAL_NAME_SIZE, "SIG%s", names[number]);
    else
        snprintf(name, SIGNAL_NAME_SIZE, "SIG%d", number);
}

/* Runs inside what interrupts the main thread, where snprintf is good too: it takes no lock. */
int signal_from_name(const char *name)
{
    char each[SIGNAL_NAME_SIZE];

    if (strncmp(name, "SIG", 3) != 0)
        return 0;
    for (int number = 1; number < _NSIG; number++) {
        signal_name(number, each);
        if (strcmp(name, each) == 0)
            return number;
    }
    return 0;
}

PUBLIC void psignal(int number, const char *text)
{
    const int kept_errno = errno;

    if (fprintf(stderr, "%s%s%s\n", text ? text : "", text ? ": " : "", strsignal(number)) >= 0)
        errno = kept_errno;
}

/* ---- To another program ---- */

static Error send_text(int number, const char *text)
{
    Error e = b2h_signal_send(number, text);

    for (int i = 0; i < TRIES && e == ERROR_TIME_LIMIT; i++) {
        sleep_ms(TRY_AGAIN_MS);
        e = b2h_signal_send(number, text);
    }
    return e;
}

/* One that would end it if it listens to no signals: its name, and then "stop". Both together, since the other side
 * counts on that. */
static Error send_name_and_stop(int number, int signal)
{
    static volatile int lock[1];
    char name[SIGNAL_NAME_SIZE];

    signal_name(signal, name);
    __lock(lock);

    Error e = send_text(number, name);

    if (e == OK)
        e = send_text(number, "stop");
    __unlock(lock);
    return e;
}

/* As a message, and not by signal_itself, which would run the function in the thread that calls. */
int signal_main_thread(int number)
{
    char name[SIGNAL_NAME_SIZE];

    if (!signals_are_read() || number == SIGKILL || number == SIGSTOP) { /* there is no function to run */
        signal_itself(number, SI_TKILL);
        return 0;
    }
    signal_name(number, name);

    const Error e = send_text(getpid(), name);

    return e == ERROR_TIME_LIMIT ? EAGAIN : error_to_errno(e);
}

/* Who doesn't read them misses nothing. */
static Error send_only_name(int number, int signal)
{
    char name[SIGNAL_NAME_SIZE];

    signal_name(signal, name);

    const Error e = b2h_signal_send(number, name);

    return e == ERROR_TIME_LIMIT ? OK : e;
}

static bool is_paused(int number)
{
    char path[40];

    snprintf(path, sizeof path, "/proc/%d/pause", number);
    return res2h_exists(path);
}

/* One that is ending isn't: its folder is still there for a moment after its parent was told. */
static bool is_there(int number)
{
    char path[32], state[12] = "";
    Database *info;

    snprintf(path, sizeof path, "/proc/%d/info", number);
    if (res2h_db_open(path, OPEN_READ, &info, NULL, 0) != OK)
        return false;

    const Error e = res2h_db_get_text(info, "state", state, sizeof state, NULL);

    res2h_db_close(info);
    return e == OK && strcmp(state, "ending") != 0;
}

static Error send_to(int number, int signal)
{
    switch (signal) {
    case SIGKILL: return b2h_process_end(number);
    case SIGTERM: return send_text(number, "stop");
    case SIGCONT: /* the kernel tells it only if it was paused */
        return is_paused(number) ? b2h_process_continue(number) : send_only_name(number, signal);
    default: break;
    }
    switch (signal_default(signal)) {
    case SIGNAL_PAUSES: return b2h_process_pause(number);
    case SIGNAL_DOES_NOTHING: return send_only_name(number, signal);
    case SIGNAL_ENDS: break;
    }
    return send_name_and_stop(number, signal);
}

/* 0, or a number of <errno.h>. signal 0: only looks whether it is there. */
static int send_signal(int number, int signal)
{
    pid_t group;

    if (!is_there(number)) /* one that has ended, and wasn't waited for, is still there */
        return child_group(number, &group) ? 0 : ESRCH;
    if (signal == 0)
        return 0;
    child_sent(number, signal); /* before, since it may end at once */

    const Error e = send_to(number, signal);

    if (e == OK || e == ERROR_GONE || !is_there(number)) /* gone: it is just ending */
        return 0;
    return e == ERROR_TIME_LIMIT ? EAGAIN : error_to_errno(e);
}

/* ---- */

static int send_to_itself(int signal, int code)
{
    if (in_child_lines()) /* there is no such program yet */
        return failed(EINVAL);
    return signal == 0 ? 0 : signal_itself(signal, code);
}

static int send_to_group(pid_t group, int signal)
{
    const bool is_own = group == own_group();
    int error = ESRCH;

    for (int number = 0; (number = child_of_group(group, number)) != 0;) {
        const int each = send_signal(number, signal);

        if (each == 0 || error != 0)
            error = each;
    }
    if (is_own) /* last: it may be the end */
        return send_to_itself(signal, SI_USER);
    return error ? failed(error) : 0;
}

PUBLIC int kill(pid_t which, int signal)
{
    if (signal < 0 || signal >= _NSIG)
        return failed(EINVAL);
    if (which == getpid())
        return send_to_itself(signal, SI_USER);
    if (which == -1)
        return failed(EPERM); /* never every program of the computer */
    if (which <= 0)
        return send_to_group(which ? -which : own_group(), signal);

    const int error = send_signal(which, signal);

    return error ? failed(error) : 0;
}

/* Not by kill: the group may be 1, and -1 is something else there. */
PUBLIC int killpg(pid_t group, int signal)
{
    if (group < 0 || signal < 0 || signal >= _NSIG)
        return failed(EINVAL);
    return send_to_group(group ? group : own_group(), signal);
}

PUBLIC int raise(int signal)
{
    if (signal < 0 || signal >= _NSIG)
        return failed(EINVAL);
    return send_to_itself(signal, SI_TKILL);
}

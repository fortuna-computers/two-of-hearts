/* posix.1: waiting for children. */
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>

#include "threads.h"
#include "start.h"

#include "../base2h/process.h"
#include "calls.h"

#define LOOK_AGAIN_MS 20
#define PIECE_MS 50 /* of a thread that can be cancelled: base2h has the wait, so nothing wakes it */

/* The bits of a status: those that the macros of <sys/wait.h> read. */
#define STATUS_FINISHED(result) (((result) & 0xff) << 8)
#define STATUS_STOPPED(signal) (signal)
#define STATUS_PAUSED(signal) ((signal) << 8 | 0x7f)
#define STATUS_CONTINUED 0xffff

static int status_of(const B2hChange *change)
{
    if (change->type == B2H_CHILD_PAUSED)
        return STATUS_PAUSED(child_pause_signal(change->end.number));
    if (change->type == B2H_CHILD_CONTINUED)
        return STATUS_CONTINUED;
    switch (change->end.how) {
    case B2H_FINISHED: return STATUS_FINISHED(change->end.result);
    case B2H_CRASHED: return STATUS_STOPPED(SIGSEGV);
    case B2H_STOPPED: break;
    }
    return STATUS_STOPPED(child_stop_signal(change->end.number));
}

/* One child, or ANY_CHILD. Its number; 0: nothing until the limit, which is 0 or FOREVER; -1, and errno. */
static pid_t wait_one(int number, int options, int *status, uint32_t limit_ms)
{
    const bool changes = options & (WUNTRACED | WCONTINUED);
    B2hChange change = { .type = B2H_CHILD_ENDED };
    int result;
    const int ended = child_take_ended(number, &result);
    const bool in_pieces = limit_ms == FOREVER && can_cancel_wait(own_thread());
    const uint32_t piece_ms = in_pieces ? PIECE_MS : limit_ms;

    if (ended) {
        *status = STATUS_FINISHED(result);
        return ended;
    }
    for (;;) {
        Error e = changes ? b2h_process_wait_change(number, &change, piece_ms)
                          : b2h_process_wait(number, &change.end, piece_ms);

        if (e == ERROR_TIME_LIMIT && in_pieces) {
            if (failed_if_cancelled())
                return -1;
            continue;
        }
        if (e == ERROR_TIME_LIMIT && limit_ms == FOREVER) /* in a signal's function: signals_cannot_come */
            return failed(EDEADLK);
        if (e == ERROR_TIME_LIMIT)
            return 0;
        if (e == ERROR_INTERRUPTED && signals_repeat_wait())
            continue;
        if (e == ERROR_NOT_FOUND)
            return failed(ECHILD);
        if (e != OK)
            return result_of(e);
        if (change.type == B2H_CHILD_PAUSED && !(options & WUNTRACED))
            continue;
        if (change.type == B2H_CHILD_CONTINUED && !(options & WCONTINUED))
            continue;
        *status = status_of(&change);
        if (change.type == B2H_CHILD_ENDED)
            child_forget(change.end.number);
        return change.end.number;
    }
}

/* base2h knows no groups, so each child of it is looked at, again and again. */
static pid_t wait_group(pid_t group, int options, int *status)
{
    for (;;) {
        bool any = false;

        for (int number = 0; (number = child_of_group(group, number)) != 0;) {
            const pid_t found = wait_one(number, options, status, 0);

            if (found > 0)
                return found;
            if (found == 0)
                any = true;
            else if (errno != ECHILD) /* another thread has just waited for it */
                return -1;
        }
        if (!any)
            return failed(ECHILD);
        if (options & WNOHANG)
            return 0;
        if (signals_cannot_come())
            return failed(EDEADLK);
        if (failed_if_cancelled())
            return -1;
        sleep_ms(LOOK_AGAIN_MS);
        if (!signals_repeat_wait())
            return failed(EINTR);
    }
}

PUBLIC pid_t waitpid(pid_t which, int *status, int options)
{
    int found_status = 0;
    pid_t found;

    if (options & ~(WNOHANG | WUNTRACED | WCONTINUED))
        return failed(EINVAL);
    if (in_child_lines())
        return failed(ECHILD); /* they are the parent's */
    pthread_testcancel();
    signals_begin_wait();
    if (which > 0 || which == -1)
        found = wait_one(which > 0 ? which : ANY_CHILD, options, &found_status, options & WNOHANG ? 0 : FOREVER);
    else
        found = wait_group(which ? -which : own_group(), options, &found_status);
    if (found < 0) /* a child that was waited for is never lost */
        pthread_testcancel();
    if (found > 0 && status)
        *status = found_status;
    return found;
}

PUBLIC pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}

/* What the child used isn't known. */
PUBLIC pid_t wait4(pid_t which, int *status, int options, struct rusage *used)
{
    const pid_t found = waitpid(which, status, options);

    if (found > 0 && used)
        memset(used, 0, sizeof *used);
    return found;
}

PUBLIC pid_t wait3(int *status, int options, struct rusage *used)
{
    return wait4(-1, status, options, used);
}

static void fill_info(siginfo_t *info, pid_t number, int status)
{
    memset(info, 0, sizeof *info);
    if (number == 0)
        return;
    info->si_signo = SIGCHLD;
    info->si_pid = number;
    info->si_uid = OWNER;
    if (WIFEXITED(status)) {
        info->si_code = CLD_EXITED;
        info->si_status = WEXITSTATUS(status);
    } else if (WIFSTOPPED(status)) {
        info->si_code = CLD_STOPPED;
        info->si_status = WSTOPSIG(status);
    } else if (WIFCONTINUED(status)) {
        info->si_code = CLD_CONTINUED;
        info->si_status = SIGCONT;
    } else {
        info->si_code = CLD_KILLED;
        info->si_status = WTERMSIG(status);
    }
}

void fill_child_info(siginfo_t *info, const B2hChange *change)
{
    fill_info(info, change->end.number, status_of(change));
}

/* base2h gives each end once, and with every other change: so WEXITED must be there, and WNOWAIT can't. */
PUBLIC int waitid(idtype_t type, id_t id, siginfo_t *info, int options)
{
    int status = 0;
    pid_t which;

    if (!(options & WEXITED) || options & ~(WEXITED | WSTOPPED | WCONTINUED | WNOHANG))
        return failed(EINVAL);
    switch (type) {
    case P_ALL: which = -1; break;
    case P_PID: which = (pid_t)id; break;
    case P_PGID: which = id ? -(pid_t)id : 0; break;
    default: return failed(EINVAL);
    }
    if (type == P_PID && which <= 0)
        return failed(EINVAL);

    const pid_t found = waitpid(which, &status, options & ~WEXITED);

    if (found < 0)
        return -1;
    if (info)
        fill_info(info, found, status);
    return 0;
}

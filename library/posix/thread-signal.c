/* posix.1: the signals of each thread. Functions run only in the main thread, so only its mask decides; what the others
 * block is kept for them, and given back. */
#include "threads.h"

#include <signal.h>

/* 0, or a number of <errno.h>, as pthread_sigmask gives it. */
static int change_mask(int how, const sigset_t *set, sigset_t *before)
{
    SignalBits old = signals_blocked_here();

    if (set) {
        const SignalBits bits = signal_bits(set);
        SignalBits wanted;

        switch (how) {
        case SIG_BLOCK: wanted = old | bits; break;
        case SIG_UNBLOCK: wanted = old & ~bits; break;
        case SIG_SETMASK: wanted = bits; break;
        default: return EINVAL;
        }
        if (signals_block(wanted, &old) < 0)
            return errno;
    }
    if (before)
        signal_bits_to_set(old, before);
    return 0;
}

PUBLIC int pthread_sigmask(int how, const sigset_t *restrict set, sigset_t *restrict before)
{
    const int kept_errno = errno, error = change_mask(how, set, before);

    errno = kept_errno;
    return error;
}

PUBLIC int sigprocmask(int how, const sigset_t *restrict set, sigset_t *restrict before)
{
    const int error = change_mask(how, set, before);

    return error ? failed(error) : 0;
}

/* To the main thread it is a signal for the program, whose function interrupts it there. */
PUBLIC int pthread_kill(pthread_t number, int signal)
{
    const int kept_errno = errno;
    PosixThread *own = own_thread();

    if (signal < 0 || signal >= _NSIG)
        return EINVAL;
    guard();

    const PosixThread *thread = find_thread(number);
    const bool is_there = thread, is_main = is_there && is_main_thread(thread);

    unguard();
    if (!is_there)
        return ESRCH;
    if (signal == 0)
        return 0;
    if (number != own->number)
        return is_main ? signal_main_thread(signal) : ENOTSUP;

    const int error = raise(signal) < 0 ? errno : 0;

    errno = kept_errno;
    return error;
}

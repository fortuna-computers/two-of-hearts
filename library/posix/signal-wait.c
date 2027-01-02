/* posix.1: waiting for signals, and jumping out of their functions. */
#include <setjmp.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "threads.h"

/* One that comes right before a wait doesn't end it (doc/developer/b2h-signal.md), so each wait is short, and then
 * looks again. */
#define PIECE_MS 50

/* ---- Until a function has run ---- */

static int wait_for_function(unsigned before)
{
    while (signals_run_count() == before) {
        if (failed_if_cancelled())
            return -1;
        res2h_wait(NULL, 0, PIECE_MS);
    }
    return failed(EINTR);
}

PUBLIC int pause(void)
{
    wait_for_function(signals_run_count());
    pthread_testcancel();
    return -1;
}

PUBLIC int sigsuspend(const sigset_t *set)
{
    const unsigned before = signals_run_count();
    SignalBits old;

    if (signals_block(signal_bits(set), &old) < 0)
        return -1;
    wait_for_function(before);
    signals_block(old, &(SignalBits){ 0 });
    pthread_testcancel();
    return failed(EINTR);
}

/* ---- Until one waits that is blocked ---- */

static int64_t now_ms(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000;
}

/* limit NULL: none. */
PUBLIC int sigtimedwait(const sigset_t *restrict set, siginfo_t *restrict info, const struct timespec *restrict limit)
{
    const SignalBits wanted = signal_bits(set);
    const unsigned before = signals_run_count();
    const bool is_main = is_main_thread(own_thread()); /* only there a function interrupts */
    siginfo_t found;
    int64_t end = 0;

    if (limit) {
        if (limit->tv_sec < 0 || limit->tv_nsec < 0 || limit->tv_nsec >= 1000000000)
            return failed(EINVAL);
        end = now_ms() + limit->tv_sec * INT64_C(1000) + (limit->tv_nsec + 999999) / 1000000;
    }
    if (signals_listen() < 0)
        return -1;
    for (;;) {
        pthread_testcancel();

        const int number = signals_take(wanted, &found);
        uint32_t piece = PIECE_MS;

        if (number) {
            if (info)
                *info = found;
            return number;
        }
        if (is_main && signals_run_count() != before)
            return failed(EINTR);
        if (limit) {
            const int64_t left = end - now_ms();

            if (left <= 0)
                return failed(EAGAIN);
            if (left < piece)
                piece = (uint32_t)left;
        }
        res2h_wait(NULL, 0, piece);
    }
}

PUBLIC int sigwaitinfo(const sigset_t *restrict set, siginfo_t *restrict info)
{
    return sigtimedwait(set, info, NULL);
}

/* Gives the error. */
PUBLIC int sigwait(const sigset_t *restrict set, int *restrict signal)
{
    int number;

    do
        number = sigtimedwait(set, NULL, NULL);
    while (number < 0 && errno == EINTR);
    if (number < 0)
        return errno;
    *signal = number;
    return 0;
}

/* ---- Jumps ---- */

/* Called by sigsetjmp (musl's, in assembly), which returns what this does: first with 0, and again after siglongjmp. Only
 * if the program wants the mask kept. */
__attribute__((visibility("hidden"))) int __sigsetjmp_tail(sigjmp_buf place, int result);
int __sigsetjmp_tail(sigjmp_buf place, int result)
{
    SignalBits bits;

    if (result) {
        memcpy(&bits, place->__ss, sizeof bits);
        signals_block(bits, &(SignalBits){ 0 });
    } else {
        sigset_t now;

        sigprocmask(SIG_SETMASK, NULL, &now);
        bits = signal_bits(&now);
        memcpy(place->__ss, &bits, sizeof bits);
    }
    return result;
}

PUBLIC _Noreturn void siglongjmp(sigjmp_buf place, int result)
{
    signals_leave_function();
    longjmp(place, result);
}

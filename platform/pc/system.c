#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

#include "kernel.h"
#include "pc.h"
#include "platform.h"

#define EMPTY_START "TWO_OF_HEARTS_EMPTY" /* =1 in the environment: an empty start */

static char **arguments;
static bool empty_start;
static uint64_t start_us;

static uint64_t monotonic_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

void system_init(char **argv)
{
    arguments = argv;
    start_us = monotonic_us();
    empty_start = getenv(EMPTY_START) != NULL;
    unsetenv(EMPTY_START); /* the next start is a normal one */
}

uint64_t time_now_us(void)
{
    return monotonic_us() - start_us;
}

void random_bytes(void *buf, size_t size)
{
    char *p = buf;

    while (size > 0) {
        ssize_t n = getrandom(p, size, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            kernel_crash("no random numbers: %s", strerror(errno));
        }
        p += n;
        size -= (size_t)n;
    }
}

bool platform_start_is_empty(void)
{
    return empty_start;
}

/* The environment, plus where the window is, and what makes the next start an empty one. */
static char **restart_environment(bool empty)
{
    static char place[96];
    /* A copy: setenv isn't safe while other threads run. Not from malloc, which may be locked for
     * ever after a crash. */
    static char *copy[4096];
    size_t count = 0;

    bool has_place = window_place(place, sizeof place);
    if (!has_place && !empty)
        return environ;
    while (environ[count])
        count++;
    if (count + 3 > sizeof copy / sizeof copy[0])
        return environ;
    memcpy(copy, environ, count * sizeof *copy);
    if (has_place)
        copy[count++] = place;
    if (empty)
        copy[count++] = EMPTY_START "=1";
    copy[count] = NULL;
    return copy;
}

/* Runs the whole program again. Open files must be O_CLOEXEC, or they stay open in it. */
_Noreturn void platform_restart(bool empty)
{
    console_restore();
    execve("/proc/self/exe", arguments, restart_environment(empty));
    kernel_crash("cannot restart: %s", strerror(errno));
}

static pthread_mutex_t ending_lock = PTHREAD_MUTEX_INITIALIZER;
static bool ending, off_sent;

/* A SIGTERM that came after another signal had ended the wait would kill the emulator once it isn't blocked. */
bool system_ending(void)
{
    sigset_t term;
    bool by_off;

    sigemptyset(&term);
    sigaddset(&term, SIGTERM);
    pthread_mutex_lock(&ending_lock);
    ending = true;
    by_off = sigtimedwait(&term, NULL, &(struct timespec){ 0 }) < 0 && off_sent;
    pthread_mutex_unlock(&ending_lock);
    return by_off;
}

/* The first thread then ends all, its window too, as with Ctrl-C. */
_Noreturn void platform_power_off(void)
{
    pthread_mutex_lock(&ending_lock);
    if (!ending) {
        off_sent = true;
        kill(getpid(), SIGTERM);
    }
    pthread_mutex_unlock(&ending_lock);
    for (;;)
        thread_sleep(FOREVER);
}

/* Linux writes their names only into a file, and the console is more than one. */
static void write_functions(void **functions, int count)
{
    char text[1024];
    ssize_t n;
    int ends[2];

    if (pipe2(ends, O_CLOEXEC | O_NONBLOCK) < 0) {
        backtrace_symbols_fd(functions, count, STDOUT_FILENO);
        return;
    }
    backtrace_symbols_fd(functions, count, ends[1]); /* a pipe has room for far more than this */
    close(ends[1]);
    while ((n = read(ends[0], text, sizeof text)) > 0)
        console_write(text, (size_t)n);
    close(ends[0]);
}

/* Says which thread it was and the functions that led here. */
static void print_functions(void)
{
    void *functions[32];
    char name[16] = "?";

    pthread_getname_np(pthread_self(), name, sizeof name);
    console_write("thread ", 7);
    console_write(name, strlen(name));
    console_write(", called from:\n", 15);

    /* These are return addresses. After a call that never returns, such as kernel_crash, that
     * is already the next function, so look one byte earlier, inside the call. */
    int count = backtrace(functions, 32);
    for (int i = 0; i < count; i++)
        functions[i] = (char *)functions[i] - 1;
    write_functions(functions, count);
}

_Noreturn void end_crashed(void)
{
    console_restore();
    abort();
}

_Noreturn void platform_halt(void)
{
    static enum { NOTHING_YET, PRINTING, IN_KSHELL, KSHELL_CRASHED } before;

    /* Each step may itself crash, and then comes here again. Only one thread is left. */
    if (before == IN_KSHELL) {
        static const char text[] = "\nkshell crashed too\n";

        before = KSHELL_CRASHED;
        console_write(text, sizeof text - 1);
        print_functions();
    } else if (before == NOTHING_YET) {
        before = PRINTING;
        print_functions();
        window_crashed();
        if (console_has_user()) {
            before = IN_KSHELL;
            kshell_crashed();
        }
        window_wait_closed();
    }
    end_crashed();
}

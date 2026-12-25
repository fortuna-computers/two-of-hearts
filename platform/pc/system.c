#include <errno.h>
#include <execinfo.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

#include "kernel.h"
#include "pc.h"
#include "platform.h"

static char **arguments;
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

void console_write(const char *text, size_t size)
{
    while (size > 0) {
        ssize_t n = write(STDOUT_FILENO, text, size);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return; /* the console itself failed: there is nowhere to say it */
        }
        text += n;
        size -= (size_t)n;
    }
}

/* The environment, plus where the window is. */
static char **restart_environment(void)
{
    static char place[96];
    size_t count = 0;

    if (!window_place(place, sizeof place))
        return environ;
    while (environ[count])
        count++;
    /* A copy: setenv isn't safe while other threads run. */
    char **copy = malloc((count + 2) * sizeof *copy);
    if (!copy)
        return environ;
    memcpy(copy, environ, count * sizeof *copy);
    copy[count] = place;
    copy[count + 1] = NULL;
    return copy;
}

/* Runs the whole program again. Open files must be O_CLOEXEC, or they stay open in it. */
_Noreturn void platform_restart(void)
{
    execve("/proc/self/exe", arguments, restart_environment());
    kernel_crash("cannot restart: %s", strerror(errno));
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
    backtrace_symbols_fd(functions, count, STDOUT_FILENO);
}

_Noreturn void platform_halt(void)
{
    static atomic_flag printed = ATOMIC_FLAG_INIT;

    if (!atomic_flag_test_and_set(&printed)) { /* printing may itself crash */
        print_functions();
        window_crashed();
        window_wait_closed();
    }
    abort(); /* ends with an error, and gdb stops here */
}

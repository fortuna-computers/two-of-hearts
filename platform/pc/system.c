#include <errno.h>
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

/* Runs the whole program again. Open files must be O_CLOEXEC, or they stay open in it. */
_Noreturn void platform_restart(void)
{
    execv("/proc/self/exe", arguments);
    kernel_crash("cannot restart: %s", strerror(errno));
}

_Noreturn void platform_halt(void)
{
    abort(); /* ends with an error, and gdb stops here */
}

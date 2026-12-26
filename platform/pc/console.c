/* The console is the terminal the emulator was started from, or whatever took its place. */
#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include "pc.h"
#include "platform.h"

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

static struct termios before; /* how the terminal was */
static atomic_bool changed;   /* before is set, and the terminal is ours */
static atomic_bool ending;

/* Linux stops a program in the background that uses the terminal. */
static bool in_foreground(void)
{
    return tcgetpgrp(STDIN_FILENO) == getpgrp();
}

void console_restore(void)
{
    atomic_store(&ending, true);
    if (atomic_exchange(&changed, false) && in_foreground())
        tcsetattr(STDIN_FILENO, TCSANOW, &before);
}

/* Each key arrives at once, and the terminal doesn't show it by itself. Ctrl-C still stops the
 * emulator. */
static void take_terminal(void)
{
    struct termios now;

    if (tcgetattr(STDIN_FILENO, &before) != 0)
        return;
    now = before;
    now.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    now.c_cc[VMIN] = 1;
    now.c_cc[VTIME] = 0;
    atexit(console_restore);
    atomic_store(&changed, true);
    tcsetattr(STDIN_FILENO, TCSANOW, &now);
    if (atomic_load(&ending)) /* console_restore may have come in between */
        tcsetattr(STDIN_FILENO, TCSANOW, &before);
}

size_t console_read(char *buf, size_t size)
{
    static bool called, is_terminal;
    struct pollfd input = { .fd = STDIN_FILENO, .events = POLLIN };

    if (!called)
        is_terminal = isatty(STDIN_FILENO);
    if (is_terminal && !in_foreground())
        return 0;
    if (!called && is_terminal && !atomic_load(&ending))
        take_terminal();
    called = true;

    if (poll(&input, 1, 0) <= 0)
        return 0;
    ssize_t n = read(STDIN_FILENO, buf, size);
    return n > 0 ? (size_t)n : 0;
}

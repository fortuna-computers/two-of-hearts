/* The console is the terminal the emulator was started from, or whatever took its place, and with
 * it the user of the PC link's socket (link.c), who sees and types the same. */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "pc.h"
#include "platform.h"

static void write_to_terminal(const char *text, size_t size)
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

void console_write(const char *text, size_t size)
{
    write_to_terminal(text, size);
    link_copy(text, size);
}

void console_send(const char *text, size_t size)
{
    console_write(text, size); /* Linux makes the thread sleep */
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
    now.c_iflag &= ~(tcflag_t)IXON; /* or Ctrl-S would stop the terminal */
    now.c_cc[VMIN] = 1;
    now.c_cc[VTIME] = 0;
    if (!threads_frozen()) /* it takes a lock; and after a crash nothing ends with exit */
        atexit(console_restore);
    atomic_store(&changed, true);
    tcsetattr(STDIN_FILENO, TCSANOW, &now);
    if (atomic_load(&ending)) /* console_restore may have come in between */
        tcsetattr(STDIN_FILENO, TCSANOW, &before);
}

static bool terminal_has_user(void)
{
    return isatty(STDIN_FILENO) && in_foreground() && !atomic_load(&ending);
}

bool console_has_user(void)
{
    return terminal_has_user() || link_has_user();
}

/* After a crash, when kshell was only for the link's user, and that one has left. */
static void end_if_alone(void)
{
    static bool had_terminal; /* it may be in the background now, and come back */
    static bool had_link;

    had_terminal = had_terminal || terminal_has_user();
    if (link_has_user())
        had_link = true;
    else if (had_link && !had_terminal && !window_is_open())
        end_crashed();
}

/* After a crash of the window's own thread, nobody else waits for the signals. */
static void answer_signals(void)
{
    sigset_t signals;
    int number;

    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGQUIT); /* or it would open kshell after a restart */
    while ((number = sigtimedwait(&signals, NULL, &(struct timespec){ 0 })) > 0)
        if (number != SIGQUIT)
            end_crashed();
}

static size_t read_terminal(char *buf, size_t size)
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

size_t console_read(char *buf, size_t size)
{
    if (threads_frozen()) {
        answer_signals();
        window_work_crashed();
        end_if_alone();
    }
    size_t n = read_terminal(buf, size);
    return n > 0 ? n : link_read(buf, size);
}

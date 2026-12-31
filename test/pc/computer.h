/* For the tests of kshell: the user of a computer, which is this program again with another
 * TEST_CASE, through a pipe or a terminal. */
#ifndef COMPUTER_H
#define COMPUTER_H

#include <ctype.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "test.h"

static pid_t computer;
static int to_computer, from_computer;
static const char *computer_case = "computer"; /* its TEST_CASE */
static const char *computer_program = "/proc/self/exe";
static const char *computer_option; /* or NULL */
static const char *size_answer; /* what the terminal says when it is asked for its size */

/* All that it wrote, without the terminal's codes. */
static char text[4 * 1024 * 1024];
static size_t text_size;
static size_t seen; /* up to here expect has looked */
/* The terminal's number of the color of each character of text, 0 for none. */
static unsigned char shown_colors[sizeof text];

static inline void start_computer(int in, int out)
{
    static int count;
    char home[512];

    snprintf(home, sizeof home, "%s/computer%d", getenv("HOME"), count++);
    text_size = seen = 0;
    text[0] = '\0';
    size_answer = NULL;
    computer = fork();
    if (computer == 0) {
        sigset_t none;

        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        setsid();
        if (isatty(in))
            ioctl(in, TIOCSCTTY, 0);
        dup2(in, STDIN_FILENO);
        dup2(out, STDOUT_FILENO);
        dup2(out, STDERR_FILENO);
        /* The emulator's folder has only one user, and this process has it. */
        mkdir(home, 0700);
        setenv("HOME", home, 1);
        setenv("TEST_CASE", computer_case, 1);
        execl(computer_program, "computer", computer_option, (char *)NULL);
        _exit(1);
    }
}

static inline void type(const char *keys)
{
    CHECK(write(to_computer, keys, strlen(keys)) == (ssize_t)strlen(keys));
}

static inline void add_without_codes(const char *bytes, ssize_t count)
{
    static enum { TEXT, ESCAPE, CODE } state;
    static unsigned number, color; /* of a code, and of what follows the last one of a color */

    for (ssize_t i = 0; i < count; i++) {
        char c = bytes[i];

        if (c == '\033') {
            state = ESCAPE;
        } else if (state == ESCAPE) {
            state = c == '[' ? CODE : TEXT;
            number = 0;
        } else if (state == CODE) {
            number = isdigit((unsigned char)c) ? number * 10 + (unsigned)(c - '0') : c == ';' ? 0 : number;
            if (c == 'm')
                color = number;
            if (isalpha((unsigned char)c)) {
                state = TEXT;
                if (c == 'n' && size_answer)
                    type(size_answer);
            }
        } else if (c != '\r' && text_size < sizeof text - 1) {
            shown_colors[text_size] = (unsigned char)color;
            text[text_size++] = c;
        }
    }
    text[text_size] = '\0';
}

/* False at the end, or after this time without anything. */
static inline bool read_more(int ms)
{
    struct pollfd input = { .fd = from_computer, .events = POLLIN };
    char bytes[4096];

    if (poll(&input, 1, ms) <= 0)
        return false;
    ssize_t count = read(from_computer, bytes, sizeof bytes);
    if (count <= 0)
        return false;
    add_without_codes(bytes, count);
    return true;
}

static inline void check_expect(const char *wanted, int line)
{
    uint64_t start = time_now_us();
    char *found;

    while (!(found = strstr(text + seen, wanted)))
        if (time_now_us() - start > SOON_US || !read_more(SOON_US / 1000)) {
            test_check(false, __FILE__, line, wanted);
            test_print(text + (text_size > 2000 ? text_size - 2000 : 0));
            kill(computer, SIGKILL);
            test_end();
        }
    seen = (size_t)(found - text) + strlen(wanted);
}

#define EXPECT(wanted) check_expect(wanted, __LINE__)

/* Reads until it ends, and returns how, as waitpid. */
static inline int wait_end(void)
{
    int status;

    while (waitpid(computer, &status, WNOHANG) == 0)
        read_more(10);
    while (read_more(0))
        ;
    return status;
}

/* It ends cleanly. */
static inline void check_end(void)
{
    int status = wait_end();

    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    EXPECT("kernel: stopped\n");
}

static inline void start_with_pipes(void)
{
    int in[2], out[2];

    CHECK(pipe2(in, O_CLOEXEC) == 0 && pipe2(out, O_CLOEXEC) == 0);
    to_computer = in[1];
    from_computer = out[0];
    start_computer(in[0], out[1]);
    close(in[0]);
    close(out[1]);
}

static inline void close_pipes(void)
{
    close(to_computer);
    close(from_computer);
}

static int terminal; /* the computer's side of it */
static struct termios terminal_before;

/* The computer in a terminal, which says its size with size_answer. */
static inline void start_with_terminal(void)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    char path[64];

    CHECK(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    CHECK(ptsname_r(master, path, sizeof path) == 0);
    terminal = open(path, O_RDWR | O_NOCTTY | O_CLOEXEC); /* or its mode is lost at the end */
    CHECK(tcgetattr(terminal, &terminal_before) == 0);
    to_computer = from_computer = master;
    start_computer(terminal, terminal);
}

/* After its end. Its mode must be as before. */
static inline void close_terminal(void)
{
    struct termios after;

    CHECK(tcgetattr(terminal, &after) == 0);
    CHECK(after.c_lflag == terminal_before.c_lflag);
    close(terminal);
    close(to_computer);
}

#endif

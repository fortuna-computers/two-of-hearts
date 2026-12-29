/* For the tests of kshell: a script, or a person, at the computer's link. */
#ifndef SCRIPT_USER_H
#define SCRIPT_USER_H

#include <pthread.h>

#include "computer.h"
#include "link-user.h"

/* What the computer also writes to its standard output, or it would wait when the pipe is full. */
static inline void *empty_pipe(void *arg)
{
    char bytes[4096];

    while (read(*(int *)arg, bytes, sizeof bytes) > 0)
        ;
    return NULL;
}

static char raw[1024 * 1024]; /* what came since the last command was sent */
static size_t raw_size;

/* Sends it, and returns what is between the marks, after the command's line. shown is that line. */
static inline char *ask_shown(const char *command, const char *shown, int line)
{
    static const char before[] = "\r\n\002";
    uint64_t start = time_now_us();
    char *begin = NULL, *end = NULL;

    raw_size = 0;
    raw[0] = '\0';
    type("\001");
    type(command);
    type("\r");
    while (!end && time_now_us() - start < SOON_US) {
        struct pollfd input = { .fd = from_computer, .events = POLLIN };

        if (poll(&input, 1, 100) <= 0)
            continue;
        ssize_t count = read(from_computer, raw + raw_size, sizeof raw - 1 - raw_size);
        if (count <= 0)
            break;
        add_without_codes(raw + raw_size, count); /* for EXPECT */
        raw_size += (size_t)count;
        raw[raw_size] = '\0';
        begin = strstr(raw, before);
        end = begin ? strstr(begin, "\003\n") : NULL;
    }
    test_check(end != NULL, __FILE__, line, command); /* it got an answer */
    if (!end) {
        test_print(text + (text_size > 2000 ? text_size - 2000 : 0));
        kill(computer, SIGKILL);
        test_end();
    }
    *end = '\0';
    begin += sizeof before - 1;
    size_t size = strlen(shown);
    test_check(strncmp(begin, shown, size) == 0 && begin[size] == '\n', __FILE__, line,
               "the command comes back");
    for (char *c = begin; *c; c++)
        if ((unsigned char)*c < ' ' && *c != '\n') {
            test_check(false, __FILE__, line, "only text and ends of line");
            break;
        }
    test_check(end[-1] == '\n', __FILE__, line, "the last line ends");
    return begin + size + 1;
}

#define ASK(command) ask_shown(command, command, __LINE__)

static int input_pipe, output_pipe;
static pthread_t pipe_reader;

/* The computer must log a line that ends in " ready" when it can be used. Then kshell opens. */
static inline void start_with_link(void)
{
    char folder[512];

    start_with_pipes();
    EXPECT(" ready\n");
    input_pipe = to_computer;
    output_pipe = from_computer;
    snprintf(folder, sizeof folder, "%s/computer0/.two-of-hearts", getenv("HOME"));
    to_computer = from_computer = connect_to(folder);
    CHECK(pthread_create(&pipe_reader, NULL, empty_pipe, &output_pipe) == 0);
    kill(computer, SIGQUIT);
    EXPECT("kshell> ");
}

static inline void end_with_link(void)
{
    kill(computer, SIGINT);
    check_end();
    CHECK(pthread_join(pipe_reader, NULL) == 0);
    close(to_computer);
    to_computer = input_pipe;
    from_computer = output_pipe;
    close_pipes();
}

#endif

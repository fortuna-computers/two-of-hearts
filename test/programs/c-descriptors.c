/* The errors and the descriptors of core.1. The first argument is a letter that says what to do. Ends with 0, or with the
 * line of what was wrong. The file must be /tmp/c-descriptors.prog, which it starts again. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>

#include "c-children.h"
#include "c/descriptors.h"
#include "c/errors.h"

#define ITSELF "/tmp/c-descriptors.prog"

#define FAILS(call, with) (errno = 0, (call) == -1 && errno == (with))

static int errors(void)
{
    int count = 0;

    NEED(error_to_errno(OK) == 0);
    for (int e = 1; strcmp(res2h_error_text((Error)e), "unknown error") != 0; e++, count++)
        NEED(error_to_errno((Error)e) > 0);
    NEED(count > 50 && error_to_errno((Error)100000) == EIO);
    NEED(error_to_errno(ERROR_FILE_NOT_FOUND) == ENOENT && error_to_errno(ERROR_NO_MEMORY) == ENOMEM);
    NEED(error_to_errno(ERROR_NETWORK_PORT_IN_USE) == EADDRINUSE);
    return 0;
}

static int numbers(void)
{
    NEED(descriptor_open("/dev/null", O_RDWR) == 3 && descriptor_open("/dev/null", O_RDWR) == 4);
    NEED(descriptor_open("/dev/null", O_RDWR) == 5 && descriptor_close(4) == 0);
    NEED(FAILS(descriptor_close(4), EBADF) && descriptor_open("/dev/null", O_RDWR) == 4);
    NEED(FAILS(descriptor_open("/tmp/none", O_RDWR), ENOENT) && descriptor_open("/dev/null", O_RDWR) == 6);

    /* Also those of the beginning, used or not. */
    NEED(descriptor_close(1) == 0 && descriptor_close(0) == 0);
    NEED(descriptor_open("/dev/null", O_RDWR) == 0 && descriptor_open("/dev/null", O_RDWR) == 1);
    NEED(descriptor_open("/dev/null", O_RDWR) == 7);

    for (int i = 8; i < DESCRIPTORS_MOST; i++)
        NEED(descriptor_open("/dev/null", O_RDONLY) == i);
    NEED(FAILS(descriptor_open("/dev/null", O_RDONLY), EMFILE));
    NEED(FAILS(descriptor_open("/tmp/not-made", O_WRONLY | O_CREAT), EMFILE) && !is_there("/tmp/not-made"));
    NEED(descriptor_close(500) == 0 && descriptor_open("/dev/null", O_RDONLY) == 500);
    for (int i = 0; i < DESCRIPTORS_MOST; i++)
        NEED(descriptor_close(i) == 0);

    static const int wrong[] = { -1, INT_MIN, 3, DESCRIPTORS_MOST - 1, DESCRIPTORS_MOST, INT_MAX };
    char byte = 0;
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; i++) {
        NEED(FAILS(descriptor_read(wrong[i], &byte, 1), EBADF) && FAILS(descriptor_write(wrong[i], &byte, 1), EBADF));
        NEED(FAILS(descriptor_move(wrong[i], 0, SEEK_SET), EBADF) && FAILS(descriptor_close(wrong[i]), EBADF));
        NEED(FAILS(descriptor_flags(wrong[i]), EBADF) && FAILS(descriptor_add_flags(wrong[i], O_APPEND), EBADF));
        NEED(!descriptor_is_file(wrong[i]));
    }
    return 0;
}

#define PATH "/tmp/descriptors"

static int flags(void)
{
    char text[20] = "";
    int a, b;

    NEED(FAILS(descriptor_open("", O_RDONLY), ENOENT) && FAILS(descriptor_open("/tmp", O_RDONLY), EISDIR));
    NEED(FAILS(descriptor_open("/tmp/no/file", O_WRONLY | O_CREAT), ENOENT));

    a = descriptor_open(PATH, O_WRONLY | O_CREAT | O_EXCL);
    NEED(a == 3 && FAILS(descriptor_open(PATH, O_WRONLY | O_CREAT | O_EXCL), EEXIST));
    NEED(descriptor_is_file(a) && descriptor_flags(a) == (O_WRONLY | O_CREAT | O_EXCL));
    NEED(descriptor_write(a, "abcdef", 6) == 6 && descriptor_write(a, "", 0) == 0);
    NEED(FAILS(descriptor_read(a, text, 1), EBADF));

    b = descriptor_open(PATH, O_RDONLY);
    NEED(b == 4 && descriptor_read(b, text, sizeof text) == 6 && strcmp(text, "abcdef") == 0);
    NEED(descriptor_read(b, text, 1) == 0 && FAILS(descriptor_write(b, "x", 1), EBADF));
    NEED(descriptor_move(b, -2, SEEK_CUR) == 4 && descriptor_move(b, -5, SEEK_END) == 1);
    NEED(descriptor_read(b, text, 1) == 1 && text[0] == 'b' && descriptor_move(b, 0, SEEK_CUR) == 2);
    NEED(FAILS(descriptor_move(b, -1, SEEK_SET), EINVAL) && FAILS(descriptor_move(b, 0, 3), EINVAL));
    NEED(descriptor_move(b, 5000000000, SEEK_SET) == 5000000000 && descriptor_read(b, text, 1) == 0);
    NEED(descriptor_close(b) == 0);

    /* The end is looked for at each write. */
    b = descriptor_open(PATH, O_WRONLY | O_APPEND);
    NEED(descriptor_write(b, "g", 1) == 1 && descriptor_write(a, "h", 1) == 1); /* in the same place */
    NEED(file_is(PATH, "abcdefh") && descriptor_write(b, "i", 1) == 1 && file_is(PATH, "abcdefhi"));
    NEED(descriptor_move(a, 0, SEEK_SET) == 0 && descriptor_add_flags(a, O_APPEND | O_CLOEXEC) == 0);
    NEED(descriptor_write(a, "j", 1) == 1 && file_is(PATH, "abcdefhij"));
    NEED(descriptor_flags(a) == (O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC));
    NEED(descriptor_close(a) == 0 && descriptor_close(b) == 0);

    a = descriptor_open(PATH, O_RDWR | O_TRUNC);
    NEED(a == 3 && file_is(PATH, "") && descriptor_write(a, "both", 4) == 4 && descriptor_move(a, 1, SEEK_SET) == 1);
    NEED(descriptor_read(a, text, sizeof text) == 3 && memcmp(text, "oth", 3) == 0 && descriptor_close(a) == 0);

    /* Creating only to read. */
    NEED(set_read_only("/tmp", "descriptors/read_only", true));
    NEED(FAILS(descriptor_open(PATH, O_WRONLY), EACCES) && descriptor_open(PATH, O_RDONLY | O_CREAT) == 3);
    NEED(descriptor_read(3, text, sizeof text) == 4 && descriptor_close(3) == 0);
    NEED(set_read_only("/tmp", "descriptors/read_only", false) && res2h_remove(PATH) == OK);
    NEED(descriptor_open(PATH, O_RDONLY | O_CREAT) == 3 && FAILS(descriptor_write(3, "x", 1), EBADF));
    NEED(descriptor_close(3) == 0 && res2h_remove(PATH) == OK);

    a = descriptor_open("/dev/null", O_RDWR);
    NEED(!descriptor_is_file(a) && FAILS(descriptor_move(a, 0, SEEK_CUR), ESPIPE) && descriptor_close(a) == 0);
    return 0;
}

static int not_given(void)
{
    char byte;

    NEED(descriptor_read(0, &byte, 1) == 0 && descriptor_write(1, "gone", 4) == 4);
    NEED(descriptor_write(2, "gone", 4) == 4 && !descriptor_is_file(0));
    NEED(descriptor_flags(0) == O_RDONLY && descriptor_flags(1) == O_WRONLY && descriptor_flags(2) == O_WRONLY);
    NEED(FAILS(descriptor_write(0, "x", 1), EBADF) && FAILS(descriptor_read(1, &byte, 1), EBADF));
    return 0;
}

/* ---- With pipes ---- */

static int given_child(void)
{
    char text[8];

    NEED(descriptor_write(1, "out", 3) == 3 && descriptor_write(2, "err", 3) == 3);
    NEED(send(b2h_program_output(), "ours") && descriptor_write(1, "again", 5) == 5);
    NEED(descriptor_read(0, text, sizeof text) == 2 && memcmp(text, "go", 2) == 0);
    NEED(descriptor_close(1) == 0 && !send(b2h_program_output(), "x"));
    NEED(descriptor_read(0, text, sizeof text) == 0);
    return 0;
}

static int given(void)
{
    Stream *input, *to, *output, *from, *error, *from_error;
    int child;

    NEED(b2h_pipe_create(&input, &to) == OK && b2h_pipe_create(&from, &output) == OK);
    NEED(b2h_pipe_create(&from_error, &error) == OK);
    NEED(start_child(ITSELF, "G", input, output, error, &child));
    NEED(res2h_stream_close(input) == OK && res2h_stream_close(output) == OK && res2h_stream_close(error) == OK);
    NEED(comes(from, "outoursagain") && comes(from_error, "err") && send(to, "go"));
    NEED(comes_end(from)); /* while it still waits for its input */
    NEED(res2h_stream_close(to) == OK);
    NEED_WORKS(end_of(child));
    NEED(comes_end(from_error) && res2h_stream_close(from) == OK && res2h_stream_close(from_error) == OK);
    return 0;
}

static void close_input(void *result)
{
    res2h_wait(NULL, 0, 50); /* the other one waits by now, most times */
    *(int *)result = descriptor_close(0);
}

static int closed_child(void)
{
    char byte;
    int thread, result = 1;

    NEED(descriptor_flags(0) == O_RDONLY && b2h_thread_start(close_input, &result, &thread) == OK);
    NEED(FAILS(descriptor_read(0, &byte, 1), EBADF));
    NEED(b2h_thread_wait(thread, SOON) == OK && result == 0);
    return 0;
}

static int closed_while_waiting(void)
{
    Stream *input, *to;
    int child;

    NEED(b2h_pipe_create(&input, &to) == OK && start_child(ITSELF, "C", input, NULL, NULL, &child));
    NEED_WORKS(end_of(child));
    NEED(res2h_stream_close(input) == OK && res2h_stream_close(to) == OK);
    return 0;
}

static int nobody_reads_child(void)
{
    char byte;

    NEED(descriptor_read(0, &byte, 1) == 0);
    NEED(FAILS(descriptor_write(1, "x", 1), EPIPE));
    return 0;
}

static int nobody_reads(void)
{
    Stream *input, *to, *output, *from;
    int child;

    NEED(b2h_pipe_create(&input, &to) == OK && b2h_pipe_create(&from, &output) == OK);
    NEED(start_child(ITSELF, "N", input, output, NULL, &child));
    NEED(res2h_stream_close(from) == OK && res2h_stream_close(to) == OK);
    NEED_WORKS(end_of(child));
    NEED(res2h_stream_close(input) == OK && res2h_stream_close(output) == OK);
    return 0;
}

/* ---- Replacing ---- */

static int replace(void)
{
    char text[8];
    int a = descriptor_open(PATH, O_RDWR | O_CREAT | O_TRUNC);

    NEED(a == 3 && descriptor_replace(a, a) == a && descriptor_write(a, "one", 3) == 3);
    NEED(descriptor_replace(a, 200) == 200 && FAILS(descriptor_flags(a), EBADF)); /* was free */
    NEED(descriptor_write(200, "two", 3) == 3 && file_is(PATH, "onetwo"));
    NEED(descriptor_replace(200, 1) == 1 && descriptor_write(1, "three", 5) == 5 && file_is(PATH, "onetwothree"));
    NEED(descriptor_is_file(1) && send(b2h_program_error(), "x"));

    a = descriptor_open("/dev/null", O_RDONLY);
    NEED(a == 3 && descriptor_replace(a, 1) == 1 && descriptor_read(1, text, 1) == 0);
    NEED(FAILS(descriptor_replace(a, 1), EBADF) && FAILS(descriptor_replace(a, a), EBADF));
    NEED(FAILS(descriptor_replace(1, -1), EBADF) && FAILS(descriptor_replace(1, DESCRIPTORS_MOST), EBADF));
    NEED(descriptor_read(1, text, 1) == 0 && res2h_remove(PATH) == OK);
    return 0;
}

int main(int count, char **args)
{
    switch (count > 1 ? args[1][0] : '\0') {
    case 'e': return errors();
    case 'n': return numbers();
    case 'f': return flags();
    case 's': return not_given();
    case 'g': return given();
    case 'G': return given_child();
    case 'c': return closed_while_waiting();
    case 'C': return closed_child();
    case 'p': return nobody_reads();
    case 'N': return nobody_reads_child();
    case 'r': return replace();
    default: return 1;
    }
}

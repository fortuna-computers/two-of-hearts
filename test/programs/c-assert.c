/* assert and abort, from res2h.1. The first argument is a letter that says what to do. The file must be /tmp/c-assert.prog,
 * which it starts again. Ends with 0, or with the line of what was wrong. */
#include <assert.h>
#include <stdlib.h>

#include "c-children.h"

#define ITSELF "/tmp/c-assert.prog"
#define TEN(x) x x x x x x x x x x
#define ASSERT_WHOLE(x) assert(x) /* with TEN already as its ten texts */

static int play(int volume)
{
    assert(volume > 0);
    return volume;
}

static void play_long(const char *text)
{
    ASSERT_WHOLE(strcmp(text, TEN("a long expression, longer than a line may be, ")) == 0);
}

static bool has(const char *text, const char *part)
{
    return strstr(text, part) != NULL;
}

/* What a child that crashes writes in its error, from the first byte to the last. */
static int errors_of(const char *letter, char *text, size_t size)
{
    Stream *write_error, *error;
    size_t length = 0, got;
    int child;
    B2hEnd end;
    Error e;

    NEED(b2h_pipe_create(&error, &write_error) == OK && start_child(ITSELF, letter, NULL, NULL, write_error, &child));
    NEED(res2h_stream_close(write_error) == OK);
    while ((e = res2h_stream_read(error, text + length, size - 1 - length, &got, SOON)) == OK)
        length += got;
    text[length] = '\0';
    NEED(e == ERROR_STREAM_END && res2h_stream_close(error) == OK);
    NEED(b2h_process_wait(child, &end, SOON) == OK && end.how == B2H_CRASHED);
    return 0;
}

static int messages(void)
{
    char text[400];

    NEED_WORKS(errors_of("a", text, sizeof text));
    NEED(strncmp(text, "Assertion failed: volume > 0 (", 30) == 0 && has(text, "c-assert.c: play: 14)\n"));
    NEED(text[strlen(text) - 1] == '\n' && strchr(text, '\n') == text + strlen(text) - 1);
    NEED_WORKS(errors_of("l", text, sizeof text));
    NEED(strlen(text) == 256 && strncmp(text, "Assertion failed: strcmp(text, ", 31) == 0 && text[255] == '\n');
    NEED_WORKS(errors_of("b", text, sizeof text));
    NEED(text[0] == '\0');
    return 0;
}

/* So that the kernel's test can look at its libraries. */
static int wait_a_little(void)
{
    Stream *log;

    NEED(res2h_stream_open("/dev/log", OPEN_WRITE, &log, 0) == OK && send(log, "waiting"));
    res2h_wait(NULL, 0, 300);
    return 0;
}

int main(int count, char **args)
{
    switch (count > 1 ? args[1][0] : '\0') {
    case 'm': return messages();
    case 'a': return play(0);
    case 'l': play_long(args[0]); break;
    case 'b': abort();
    case 'W': return wait_a_little();
    }
    return 1;
}

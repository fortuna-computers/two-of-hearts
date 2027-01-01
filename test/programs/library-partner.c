/* The second program of library-communication.c. The first argument is a letter that says what it does, the second the
 * path of the first one's `shared`. Returns 0, or the line of the first thing that wasn't as it should. What it writes
 * in its output says that it got that far. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define SOON 20000

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static void tell(const char *text)
{
    res2h_stream_write(b2h_program_output(), text, strlen(text), NULL, FOREVER);
}

static Error open_in(const char *folder, const char *name, unsigned how, Stream **stream)
{
    char path[128];

    strcat(strcat(strcpy(path, folder), "/"), name);
    return res2h_stream_open(path, how, stream, 0);
}

/* Answers each message of the first one with its length, until an empty one. */
static int answer(const char *its, int parent)
{
    Stream *in, *out;
    char text[32];
    size_t got;
    int sender;

    NEED(open_in(its, "to-partner", OPEN_READ, &in) == OK && open_in(its, "to-first", OPEN_WRITE, &out) == OK);
    do {
        NEED(b2h_message_receive(in, text, sizeof text, &got, &sender, SOON) == OK && sender == parent);
        char length = (char)got;
        NEED(b2h_message_send(out, &length, 1, SOON) == OK);
    } while (got > 0);
    return 0;
}

/* A stream of its own, which the first one writes to until this program ends: when its input ends. */
static int receiver(void)
{
    const StreamOptions messages = { .message = 16 };
    char path[128], byte;

    strcat(strcpy(path, b2h_process_shared()), "/mine");
    NEED(res2h_create_stream(path, &messages) == OK);
    tell(path);
    res2h_stream_read(b2h_program_input(), &byte, 1, NULL, SOON);
    return 0;
}

/* Changes what the first one shares, once that one has let go of the lock. */
static int memory(const char *its)
{
    char path[128];
    Block *block;
    void *shared;
    size_t size;

    strcat(strcpy(path, its), "/pixels");
    NEED(b2h_memory_open(path, OPEN_WRITE, &block, &shared, &size) == OK && size == 100);
    char *bytes = shared;
    NEED(bytes[0] == 'A' && res2h_lock(HANDLE(block), 0, NULL) == ERROR_TIME_LIMIT);
    tell("locked");
    NEED(res2h_lock(HANDLE(block), SOON, NULL) == OK && bytes[1] == 'B');
    bytes[2] = 'C';
    NEED(res2h_unlock(HANDLE(block)) == OK && res2h_block_close(block) == OK);
    return 0;
}

/* Found by its name, until its input ends. */
static int named(void)
{
    char path[128], byte;

    NEED(b2h_process_register("lib/partner") == OK);
    strcat(strcpy(path, b2h_process_shared()), "/commands");
    NEED(res2h_create_stream(path, NULL) == OK);
    tell("named");
    res2h_stream_read(b2h_program_input(), &byte, 1, NULL, SOON);
    return 0;
}

/* A terminal that ends, with its pty, when its input ends. */
static int terminal(void)
{
    char path[128], byte;

    NEED(b2h_pty_own() && strcmp(b2h_pty_own(), "/tmp/a terminal") == 0);
    NEED(b2h_pty_create(80, 25, path, sizeof path) == OK);
    tell(path);
    res2h_stream_read(b2h_program_input(), &byte, 1, NULL, SOON);
    return 0;
}

int main(int count, char **args)
{
    if (count < 3)
        return -1;
    switch (args[1][0]) {
    case 'a': return answer(args[2], atoi(args[2] + strlen("/proc/")));
    case 'r': return receiver();
    case 'm': return memory(args[2]);
    case 'n': return named();
    case 'p': return terminal();
    }
    return -1;
}

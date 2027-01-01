/* base2h, messages, shared memory, names and ptys, by a program that uses the library: test/kernel/library-communication.c
 * starts it, with library-partner.c as the second program. The first argument is a letter that says which. Returns 0, or
 * the line of the first thing that wasn't as it should, which it also logs. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define PARTNER "/tmp/library-partner.prog"
#define SOON 20000 /* a limit that only an error reaches */

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

/* A path in a folder, in memory of the caller. */
static const char *in(char path[128], const char *folder, const char *name)
{
    return strcat(strcat(strcpy(path, folder), "/"), name);
}

static const char *own(char path[128], const char *name)
{
    return in(path, b2h_process_shared(), name);
}

/* The partner, and the pipes from its output and to its input. */
typedef struct {
    int number;
    Stream *from, *to;
} Partner;

static bool start(const char *letter, Partner *partner)
{
    const char *args[] = { "library-partner", letter, b2h_process_shared(), NULL };
    Stream *input, *output;

    if (b2h_pipe_create(&input, &partner->to) != OK || b2h_pipe_create(&partner->from, &output) != OK ||
        b2h_process_start(PARTNER, args, input, output, NULL, &partner->number) != OK)
        return false;
    return res2h_stream_close(input) == OK && res2h_stream_close(output) == OK;
}

/* One write of the partner, as text. */
static bool hears(const Partner *partner, char *text, size_t size)
{
    size_t got = 0;

    if (res2h_stream_read(partner->from, text, size - 1, &got, SOON) != OK)
        return false;
    text[got] = '\0';
    return true;
}

/* Ends it, by the end of its input, and checks that all went well there. */
static bool finish(Partner *partner)
{
    B2hEnd end;

    if (partner->to && res2h_stream_close(partner->to) != OK)
        return false;
    partner->to = NULL;
    if (b2h_process_wait(partner->number, &end, SOON) != OK || res2h_stream_close(partner->from) != OK)
        return false;
    if (end.how == B2H_FINISHED && end.result == 0)
        return true;
    fail(end.result); /* the line in library-partner.c */
    return false;
}

static int messages(void)
{
    const StreamOptions of_messages = { .message = 32 }, small = { .message = 16, .queue = 32 };
    char path[128], text[32] = "0123456789", answer;
    Stream *to, *from;
    Partner partner;
    size_t got;
    int sender;

    NEED(res2h_create_stream(own(path, "to-partner"), &of_messages) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &to, 0) == OK);
    NEED(res2h_create_stream(own(path, "to-first"), &of_messages) == OK);
    NEED(res2h_stream_open(path, OPEN_READ, &from, 0) == OK);
    NEED(start("a", &partner));
    for (int size = 10; size >= 0; size -= 5) { /* the last is empty, and ends it */
        NEED(b2h_message_send(to, text, (size_t)size, SOON) == OK);
        NEED(b2h_message_receive(from, &answer, 1, &got, &sender, SOON) == OK);
        NEED(got == 1 && answer == size && sender == partner.number);
    }
    NEED(finish(&partner));

    /* Too long for who reads: it stays. */
    NEED(res2h_stream_close(to) == OK && res2h_stream_close(from) == OK);
    NEED(res2h_create_stream(own(path, "small"), &small) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &to, 0) == OK);
    NEED(b2h_message_send(to, text, 10, 0) == OK);
    NEED(b2h_message_receive(to, text, 4, &got, &sender, 0) == ERROR_STREAM_MESSAGE_TOO_LONG && got == 10);
    NEED(b2h_message_receive(to, text, sizeof text, NULL, NULL, 0) == OK && memcmp(text, "0123456789", 10) == 0);
    NEED(b2h_message_receive(to, text, sizeof text, &got, &sender, 20) == ERROR_TIME_LIMIT);

    /* Full. */
    int sent = 0;
    Error e;
    while ((e = b2h_message_send(to, text, 16, 0)) == OK)
        NEED(++sent < 10);
    NEED(e == ERROR_TIME_LIMIT && sent > 0 && b2h_message_send(to, text, 16, 20) == ERROR_TIME_LIMIT);
    for (; sent > 0; sent--)
        NEED(b2h_message_receive(to, text, sizeof text, &got, &sender, 0) == OK && got == 16 &&
             sender == process_own()->number);
    NEED(b2h_message_receive(to, text, sizeof text, &got, &sender, 0) == ERROR_TIME_LIMIT);
    NEED(res2h_stream_close(to) == OK && res2h_remove(own(path, "small")) == OK);
    NEED(res2h_remove(own(path, "to-partner")) == OK && res2h_remove(own(path, "to-first")) == OK);

    /* The receiver goes away. */
    NEED(start("r", &partner) && hears(&partner, path, sizeof path));
    NEED(res2h_stream_open(path, OPEN_WRITE, &to, 0) == OK && b2h_message_send(to, text, 4, SOON) == OK);
    NEED(finish(&partner) && b2h_message_send(to, text, 4, SOON) == ERROR_GONE);
    NEED(res2h_stream_close(to) == OK);
    return 0;
}

static int memory(void)
{
    char path[128], text[16];
    Block *block, *other;
    void *shared, *again;
    Partner partner;
    size_t size;

    NEED(res2h_create_block(own(path, "pixels"), 100) == OK);
    NEED(b2h_memory_open(path, OPEN_WRITE, &block, &shared, &size) == OK && size == 100);
    char *bytes = shared;
    bytes[0] = 'A';
    NEED(res2h_lock(HANDLE(block), 0, NULL) == OK && start("m", &partner));
    NEED(hears(&partner, text, sizeof text) && strcmp(text, "locked") == 0);
    bytes[1] = 'B';
    NEED(bytes[2] == 0 && res2h_unlock(HANDLE(block)) == OK);
    NEED(finish(&partner) && bytes[2] == 'C');

    /* Only to read. */
    NEED(b2h_memory_open(path, OPEN_READ, &other, &again, &size) == OK && size == 100);
    NEED(memcmp(again, "ABC", 3) == 0 && res2h_block_close(other) == OK);
    NEED(res2h_block_close(block) == OK && res2h_remove(path) == OK);

    /* A file: saved when it is closed. */
    NEED(res2h_block_open("/tmp/shared.txt", OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &block) == OK);
    NEED(res2h_block_write(block, 0, "hello", 5, NULL) == OK && res2h_block_close(block) == OK);
    NEED(b2h_memory_open("/tmp/shared.txt", OPEN_WRITE, &block, &shared, &size) == OK && size == 5);
    memcpy(shared, "HE", 2);
    NEED(res2h_block_close(block) == OK);
    NEED(res2h_block_open("/tmp/shared.txt", OPEN_READ, &block) == OK);
    NEED(res2h_block_read(block, 0, text, 5, &size) == OK && size == 5 && memcmp(text, "HEllo", 5) == 0);
    NEED(res2h_block_close(block) == OK && res2h_remove("/tmp/shared.txt") == OK);

    /* Nothing stays open after an error. */
    block = other, shared = again, size = 1;
    NEED(b2h_memory_open("/tmp/none", OPEN_READ, &block, &shared, &size) == ERROR_FILE_NOT_FOUND);
    NEED(!block && !shared && size == 0);
    NEED(res2h_create_block(own(path, "lock"), 0) == OK);
    block = other, shared = again;
    NEED(b2h_memory_open(path, OPEN_WRITE, &block, &shared, &size) == OK && size == 0); /* a pointer to nothing */
    NEED(block && shared && res2h_block_close(block) == OK && res2h_remove(path) == OK);
    return 0;
}

static int names(void)
{
    char path[128], text[16];
    Partner partner;
    Stream *commands;
    Database *db;

    NEED(strncmp(b2h_process_shared(), "/proc/", 6) == 0 && b2h_process_shared() == b2h_process_shared());
    NEED(atoi(b2h_process_shared() + 6) == process_own()->number);
    NEED(res2h_db_open(b2h_process_shared(), OPEN_READ, &db, NULL, 0) == OK && res2h_db_close(db) == OK);
    NEED(start("n", &partner) && hears(&partner, text, sizeof text) && strcmp(text, "named") == 0);
    NEED(res2h_stream_open("/proc/lib/partner/shared/commands", OPEN_WRITE, &commands, 0) == OK);
    NEED(res2h_stream_close(commands) == OK);
    NEED(b2h_process_register("lib/partner") == ERROR_FILE_EXISTS && b2h_process_register(NULL) == ERROR_BAD_REQUEST);
    NEED(finish(&partner) && b2h_process_register("lib/partner") == OK);
    NEED(res2h_db_open(in(path, "/proc/lib/partner", "shared"), OPEN_READ, &db, NULL, 0) == OK);
    NEED(res2h_db_close(db) == OK);
    return 0;
}

static bool reads(Stream *stream, const char *text)
{
    char found[64];
    size_t size = 0, got;

    while (size < strlen(text) &&
           res2h_stream_read(stream, found + size, sizeof found - size, &got, SOON) == OK)
        size += got;
    return size == strlen(text) && memcmp(found, text, size) == 0;
}

static bool writes(Stream *stream, const char *text)
{
    return res2h_stream_write(stream, text, strlen(text), NULL, SOON) == OK;
}

static int ptys(void)
{
    char first[128], second[128], path[128], expected[128];
    Stream *keys, *screen, *input, *output, *changes;
    Database *terminal, *program;
    Partner partner;
    int64_t columns;
    char byte;

    NEED(b2h_pty_create(0, 25, path, sizeof path) == ERROR_BAD_REQUEST);
    NEED(b2h_pty_create(80, 1001, path, sizeof path) == ERROR_BAD_REQUEST);
    NEED(b2h_pty_create(80, 25, path, strlen(own(expected, "pty1"))) == ERROR_BAD_REQUEST);
    NEED(!res2h_exists(expected));
    NEED(b2h_pty_create(80, 25, first, strlen(expected) + 1) == OK && strcmp(first, expected) == 0);
    NEED(b2h_pty_create(1, 1000, second, sizeof second) == OK && strcmp(second, own(expected, "pty2")) == 0);
    NEED(res2h_remove(first) == OK && !res2h_exists(first));
    NEED(b2h_pty_create(80, 25, first, sizeof first) == OK && strcmp(first, own(expected, "pty1")) == 0);

    /* Text through both streams, as a terminal and a program in it. */
    NEED(res2h_stream_open(in(path, first, "input"), OPEN_WRITE, &keys, 0) == OK);
    NEED(res2h_stream_open(path, OPEN_READ, &input, 0) == OK);
    NEED(res2h_stream_open(in(path, first, "output"), OPEN_READ, &screen, 0) == OK);
    NEED(res2h_stream_open(path, OPEN_WRITE, &output, 0) == OK);
    NEED(writes(keys, "lx\x7fs\r") && reads(input, "ls\n") && reads(screen, "lx\b \bs\r\n"));
    NEED(writes(output, "a.txt\n") && reads(screen, "a.txt\r\n"));

    /* The terminal changes its size, and the program hears it. */
    NEED(res2h_db_open(in(path, first, "settings"), OPEN_WRITE, &terminal, NULL, 0) == OK);
    NEED(res2h_db_open(path, OPEN_READ, &program, NULL, 0) == OK);
    NEED(res2h_db_subscribe(program, "columns", &changes) == OK);
    NEED(res2h_db_set_int(terminal, "columns", 132) == OK && res2h_flush(HANDLE(terminal), NULL) == OK);
    NEED(res2h_stream_read(changes, &byte, 1, NULL, SOON) == OK);
    NEED(res2h_db_get_int(program, "columns", &columns) == OK && columns == 132);
    NEED(res2h_stream_close(changes) == OK && res2h_db_close(program) == OK && res2h_db_close(terminal) == OK);
    NEED(res2h_stream_close(keys) == OK && res2h_stream_close(input) == OK);
    NEED(res2h_stream_close(screen) == OK && res2h_stream_close(output) == OK);
    NEED(res2h_remove(first) == OK && res2h_remove(second) == OK);

    /* The variable, and a terminal that ends. */
    NEED(b2h_program_set_env("TERMINAL", NULL) == OK && !b2h_pty_own());
    NEED(b2h_program_set_env("TERMINAL", "") == OK && !b2h_pty_own());
    NEED(b2h_program_set_env("TERMINAL", "/tmp/a terminal") == OK);
    NEED(strcmp(b2h_pty_own(), "/tmp/a terminal") == 0);
    NEED(start("p", &partner) && hears(&partner, first, sizeof first));
    NEED(res2h_stream_open(in(path, first, "output"), OPEN_READ, &screen, 0) == OK);
    NEED(finish(&partner) && res2h_stream_read(screen, &byte, 1, NULL, SOON) == ERROR_GONE);
    NEED(res2h_stream_close(screen) == OK && b2h_program_set_env("TERMINAL", NULL) == OK);
    return 0;
}

int main(int count, char **args)
{
    if (count < 2)
        return -1;
    switch (args[1][0]) {
    case 'g': return messages();
    case 'm': return memory();
    case 'n': return names();
    case 'p': return ptys();
    }
    return -1;
}

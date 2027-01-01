/* For Andre to try base2h's communication: starts itself again as a second program, and the two talk; then the first
 * draws in memory that both have, and the second shows it. It must stay where it was started from. Also run by
 * test/user/library.py. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"
#include "say.h"

#define WIDTH 9
#define HEIGHT 5
#define SOON 5000

static const char *const heart[HEIGHT] = { " ## ## ", "#########", " #######", "   ###", "    #" };

static void need(Error e, const char *what)
{
    if (e == OK)
        return;
    say("failed: %s: %s\n", what, res2h_error_text(e));
    exit(1);
}

static const char *in(char path[128], const char *folder, const char *name)
{
    return strcat(strcat(strcpy(path, folder), "/"), name);
}

static void send(Stream *to, const char *text)
{
    need(b2h_message_send(to, text, strlen(text), SOON), "sending");
}

/* Says what came, and who sent it. */
static void hear(Stream *from, const char *who)
{
    char text[64];
    size_t got;
    int sender;

    need(b2h_message_receive(from, text, sizeof text - 1, &got, &sender, SOON), "receiving");
    text[got] = '\0';
    say("the %s one heard from program %d: %s\n", who, sender, text);
}

static int second(const char *its)
{
    char path[128];
    Stream *from, *to;
    Block *block;
    void *memory;
    size_t size;

    need(res2h_stream_open(in(path, its, "to-second"), OPEN_READ, &from, 0), "opening to-second");
    need(res2h_stream_open(in(path, its, "to-first"), OPEN_WRITE, &to, 0), "opening to-first");
    hear(from, "second");
    send(to, "yes, I do");
    hear(from, "second"); /* the drawing is ready */
    need(b2h_memory_open(in(path, its, "picture"), OPEN_READ, &block, &memory, &size), "opening the picture");
    for (size_t y = 0; y < size / WIDTH; y++) {
        char line[WIDTH + 1] = { 0 };

        memcpy(line, (const char *)memory + y * WIDTH, WIDTH);
        say("  %s\n", line);
    }
    res2h_block_close(block);
    send(to, "a heart");
    return 0;
}

static void find_own_path(char *path, size_t size)
{
    char info[128];
    Database *db;

    strcpy(info, b2h_process_shared()); /* "/proc/12/shared", and beside it is "info" */
    strcpy(strrchr(info, '/'), "/info");
    need(res2h_db_open(info, OPEN_READ, &db, NULL, 0), "its info");
    need(res2h_db_get_text(db, "path", path, size, NULL), "its path");
    res2h_db_close(db);
}

static void first(void)
{
    const StreamOptions messages = { .message = 64 };
    const char *shared = b2h_process_shared();
    char own_path[256], path[128];
    Stream *from, *to;
    Block *block;
    void *memory;
    size_t size;
    int number;

    need(res2h_create_stream(in(path, shared, "to-second"), &messages), "creating a stream");
    need(res2h_stream_open(path, OPEN_WRITE, &to, 0), "opening it");
    need(res2h_create_stream(in(path, shared, "to-first"), &messages), "creating a stream");
    need(res2h_stream_open(path, OPEN_READ, &from, 0), "opening it");
    need(res2h_create_block(in(path, shared, "picture"), WIDTH * HEIGHT), "creating shared memory");
    need(b2h_memory_open(path, OPEN_WRITE, &block, &memory, &size), "opening it");

    need(b2h_process_register("try-communication"), "choosing a name");
    say("found by others in /proc/try-communication\n");
    find_own_path(own_path, sizeof own_path);
    const char *args[] = { own_path, "second", "/proc/try-communication/shared", NULL };
    need(b2h_process_start(own_path, args, NULL, NULL, NULL, &number), "starting a program");

    send(to, "do you hear me?");
    hear(from, "first");
    for (int y = 0; y < HEIGHT; y++)
        memcpy((char *)memory + y * WIDTH, heart[y], strlen(heart[y]));
    send(to, "look at the picture");
    hear(from, "first");
    need(b2h_process_wait(number, NULL, SOON), "waiting");
    res2h_block_close(block);
    res2h_stream_close(to);
    res2h_stream_close(from);
}

int main(int count, char **args)
{
    if (count > 2 && strcmp(args[1], "second") == 0)
        return second(args[2]);
    first();
    say("all done\n");
    return 0;
}

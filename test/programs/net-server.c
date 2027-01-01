/* A server for two visitors at once, which gets back all that they send, and "bye" after their end. By the letter of
 * its second argument: c creates it, as `echo` and at any free port; s takes the short way, the path of the third.
 * Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define LIMIT_MS 20000
#define VISITORS 2
#define ENTRY "/net/tcp/connections/echo"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static Error create(Stream **server)
{
    Database *all;
    Error e = db_open("/net/tcp/connections", OPEN_WRITE, &all, NULL, 0);

    if (e != OK)
        return e;
    e = db_set_empty(all, "echo", DB_OBJECT);
    if (e == OK)
        e = db_set_int(all, "echo/port", 0);
    Error closed = db_close(all);
    if (e == OK)
        e = closed;
    return e == OK ? stream_open(ENTRY "/data", OPEN_READ, server, 0) : e;
}

/* The next one's `data`. Its message is the address, a space and the folder. */
static Error open_visitor(Stream *server, Stream **visitor)
{
    char message[120], *folder = message;
    size_t got;
    Error e = stream_read(server, message, sizeof message - sizeof "/data", &got, LIMIT_MS);

    if (e != OK)
        return e;
    __builtin_memcpy(message + got, "/data", sizeof "/data");
    while (*folder && *folder != ' ')
        folder++;
    return *folder ? stream_open(folder + 1, OPEN_WRITE, visitor, 0) : ERROR_BAD_TEXT;
}

static int serve(Stream *server)
{
    static char piece[2000];
    Stream *visitors[VISITORS];
    Wait waits[VISITORS];
    int left = VISITORS;

    LOG("waiting");
    /* Both are here before the first is answered. */
    for (int i = 0; i < VISITORS; i++) {
        NEED(open_visitor(server, &visitors[i]) == OK);
        waits[i] = (Wait){ HANDLE(visitors[i]), WAIT_READ, false };
    }
    while (left > 0) {
        NEED(res_wait(waits, left, LIMIT_MS) == OK);
        for (int i = left - 1; i >= 0; i--) {
            Stream *visitor = (Stream *)waits[i].handle;
            size_t got;

            if (!waits[i].ready)
                continue;
            Error e = stream_read(visitor, piece, sizeof piece, &got, 0);
            if (e == OK) {
                NEED(stream_write(visitor, piece, got, NULL, LIMIT_MS) == OK);
                continue;
            }
            NEED(e == ERROR_STREAM_END);
            stream_write(visitor, "bye", 3, NULL, LIMIT_MS); /* one that closed doesn't hear it */
            NEED(stream_close(visitor) == OK);
            waits[i] = waits[--left];
        }
    }
    NEED(stream_close(server) == OK);
    return 0;
}

int main(int argc, char **argv)
{
    Stream *server;

    if (argc < 3)
        return -1;
    if (argv[1][0] == 'c')
        NEED(create(&server) == OK);
    else
        NEED(stream_open(argv[2], OPEN_READ, &server, 0) == OK);
    return serve(server);
}

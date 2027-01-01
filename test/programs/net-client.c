/* A client of net-server.c, in the way that the letter of its second argument says. The third is the server's
 * address, such as 127.0.0.1:4000. Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define LIMIT_MS 20000
#define ENTRY "/net/tcp/connections/page1"
#define BIG 20000 /* more than one piece of the network's */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static bool same(const char *a, const char *b, size_t size)
{
    while (size > 0 && *a++ == *b++)
        size--;
    return size == 0;
}

static const char *path_to(const char *address)
{
    static char path[80] = "/net/tcp/";
    size_t at = 9;

    while (*address && at < sizeof path - 1)
        path[at++] = *address++;
    path[at] = '\0';
    return path;
}

static char letter(int i)
{
    return (char)('a' + i % 23);
}

/* Until `size` bytes came. */
static Error read_all(Stream *s, char *to, size_t size)
{
    size_t got;
    Error e = OK;

    for (; size > 0 && e == OK; to += got, size -= got) {
        got = 0;
        e = stream_read(s, to, size, &got, LIMIT_MS);
    }
    return e;
}

/* Opens the path, writes, reads and closes. */
static int short_way(const char *address)
{
    char text[5];
    Stream *s;

    NEED(stream_open(path_to(address), OPEN_WRITE, &s, LIMIT_MS) == OK);
    NEED(stream_write(s, "hello", 5, NULL, LIMIT_MS) == OK);
    NEED(read_all(s, text, 5) == OK && same(text, "hello", 5));
    NEED(stream_close(s) == OK);
    return 0;
}

/* Creates the connection, waits for it with res_wait, ends its sending side, and reads the rest. */
static int with_control(const char *address)
{
    static char big[BIG];
    char text[16];
    size_t got;
    int64_t number;
    bool sending;
    Database *all, *settings;
    Stream *s;

    NEED(db_open("/net/tcp/connections", OPEN_WRITE, &all, NULL, 0) == OK);
    NEED(db_set_empty(all, "page1", DB_OBJECT) == OK && db_set_text(all, "page1/to", address) == OK);
    NEED(res_flush(HANDLE(all), NULL) == OK && stream_open(ENTRY "/data", OPEN_WRITE, &s, 0) == OK);
    Wait wait = { HANDLE(s), WAIT_WRITE, false };
    NEED(res_wait(&wait, 1, LIMIT_MS) == OK && wait.ready);

    NEED(db_open(ENTRY "/settings", OPEN_WRITE, &settings, NULL, 0) == OK);
    NEED(db_get_text(settings, "state", text, sizeof text, NULL) == OK && same(text, "open", 5));
    NEED(db_get_int(settings, "program", &number) == OK && number == process_own()->number);

    for (int i = 0; i < BIG; i++)
        big[i] = letter(i);
    NEED(stream_write(s, big, BIG, NULL, LIMIT_MS) == OK);
    NEED(db_set_bool(settings, "sending", false) == OK && res_flush(HANDLE(settings), NULL) == OK);
    NEED(db_get_bool(settings, "sending", &sending) == OK && !sending);
    NEED(stream_write(s, "x", 1, NULL, LIMIT_MS) == ERROR_BAD_REQUEST);

    /* All of it back, and then what the server says only after the end. */
    for (int i = 0; i < BIG; i++)
        big[i] = 0;
    NEED(read_all(s, big, BIG) == OK);
    for (int i = 0; i < BIG; i++)
        NEED(big[i] == letter(i));
    NEED(read_all(s, text, 3) == OK && same(text, "bye", 3));
    wait.wanted = WAIT_READ;
    NEED(res_wait(&wait, 1, LIMIT_MS) == OK && wait.ready);
    NEED(stream_read(s, text, 1, &got, LIMIT_MS) == ERROR_STREAM_END);

    NEED(stream_close(s) == OK);
    NEED(db_get_text(settings, "state", text, sizeof text, NULL) == OK && same(text, "ended", 6));
    NEED(db_close(settings) == OK && db_close(all) == OK);
    NEED(db_open(ENTRY "/settings", OPEN_READ, &settings, NULL, 0) == ERROR_FILE_NOT_FOUND);
    return 0;
}

/* Crashes with three connections open, when a byte comes through the last. */
static int crash(const char *address)
{
    char text[1];
    Stream *s;

    for (int i = 0; i < 3; i++)
        NEED(stream_open(path_to(address), OPEN_WRITE, &s, LIMIT_MS) == OK);
    LOG("waiting");
    NEED(read_all(s, text, 1) == OK);
    *(volatile int *)8 = 1;
    return __LINE__; /* it is still there */
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return -1;
    switch (argv[1][0]) {
    case 's': return short_way(argv[2]);
    case 'c': return with_control(argv[2]);
    case 'x': return crash(argv[2]);
    }
    return -1;
}

/* Takes the lock of what is at the path of the third argument, in the way that the letter of the second one
 * says. Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define BAD ((void *)8)

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* All the errors. path: a file. */
static int all_calls(const char *path)
{
    Stream *s;
    Block *b;
    Database *db;
    Keys *keys;
    bool died = true;

    NEED(stream_open(path, OPEN_READ, &s, 0) == OK && block_open(path, OPEN_READ, &b) == OK);
    NEED(db_open("/tmp", OPEN_READ, &db, NULL, 0) == OK && db_keys_start(db, "", &keys) == OK);
    NEED(res_unlock(HANDLE(s)) == ERROR_BAD_REQUEST);
    NEED(res_lock(HANDLE(s), 0, &died) == OK && !died);
    NEED(res_lock(HANDLE(s), FOREVER, &died) == ERROR_BAD_REQUEST);
    NEED(res_lock(HANDLE(b), FOREVER, NULL) == ERROR_BAD_REQUEST); /* the same file */
    NEED(res_lock(HANDLE(db), 0, NULL) == OK && res_unlock(HANDLE(db)) == OK);
    NEED(res_unlock(HANDLE(db)) == ERROR_BAD_REQUEST);
    NEED(res_unlock(HANDLE(b)) == OK && res_unlock(HANDLE(s)) == ERROR_BAD_REQUEST);

    /* Closing it doesn't give it back. */
    NEED(res_lock(HANDLE(s), FOREVER, NULL) == OK && stream_close(s) == OK && block_close(b) == OK);
    NEED(res_unlock(HANDLE(s)) == ERROR_BAD_REQUEST && res_lock(HANDLE(s), 0, NULL) == ERROR_BAD_REQUEST);
    NEED(stream_open(path, OPEN_READ, &s, 0) == OK && res_lock(HANDLE(s), 0, NULL) == ERROR_BAD_REQUEST);
    NEED(res_unlock(HANDLE(s)) == OK);
    NEED(res_lock((Handle *)keys, 0, NULL) == ERROR_BAD_REQUEST);
    NEED(res_unlock((Handle *)keys) == ERROR_BAD_REQUEST);
    return 0;
}

/* Adds 1 many times to the number in a block, in two steps. */
static int count(const char *path, bool locked, int rounds)
{
    Block *b;
    uint32_t number;
    bool died;

    NEED(block_open(path, OPEN_WRITE, &b) == OK);
    for (int i = 0; i < rounds; i++) {
        if (locked)
            NEED(res_lock(HANDLE(b), FOREVER, &died) == OK && !died);
        NEED(block_read(b, 0, &number, sizeof number, NULL) == OK);
        number++;
        NEED(block_write(b, 0, &number, sizeof number, NULL) == OK);
        if (locked)
            NEED(res_unlock(HANDLE(b)) == OK);
    }
    return 0;
}

/* Ends with the lock: finished, crashed, or to be stopped. */
static int hold(const char *path, char how)
{
    Block *b;

    NEED(block_open(path, OPEN_WRITE, &b) == OK && res_lock(HANDLE(b), FOREVER, NULL) == OK);
    if (how == 'c')
        *(volatile int *)BAD = 1;
    if (how == 's') {
        LOG("waiting");
        sleep_ms(FOREVER);
    }
    return 0;
}

/* Waits for it, and returns whether the last one had ended with it, or the error, as a number below 0. */
static int take(const char *path, uint32_t limit_ms)
{
    Block *b;
    bool died = true;

    NEED(block_open(path, OPEN_WRITE, &b) == OK);
    if (limit_ms > 0)
        LOG("waiting");
    Error e = res_lock(HANDLE(b), limit_ms, &died);
    if (e != OK)
        return -(int)e;
    NEED(res_unlock(HANDLE(b)) == OK);
    return died;
}

/* ---- For kshell to look at ---- */

/* Takes the lock and keeps it. path: of the same file as main's, but another path. */
static void take_and_sleep(void *path)
{
    Block *b;

    if (block_open(path, OPEN_READ, &b) == OK && res_lock(HANDLE(b), FOREVER, NULL) == OK)
        sleep_ms(FOREVER);
}

/* Holds two locks, while a thread waits for that of `path`. With each byte from the pipe it gives one back. */
static int hold_two(const char *path, char *link)
{
    Stream *pipe, *other;
    Block *b;
    char byte;

    NEED(stream_open("/shared/pipe", OPEN_READ, &pipe, 0) == OK);
    NEED(block_open(path, OPEN_READ, &b) == OK && res_lock(HANDLE(b), 0, NULL) == OK && block_close(b) == OK);
    NEED(stream_open("/tmp/other", OPEN_READ, &other, 0) == OK && res_lock(HANDLE(other), 0, NULL) == OK);
    LOG(""); /* before the thread: see log_text */
    NEED(thread_start("taker", take_and_sleep, link, 0, NULL) == OK);
    LOG("waiting");
    NEED(stream_read(pipe, &byte, 1, NULL, FOREVER) == OK && res_unlock(HANDLE(other)) == OK);
    NEED(stream_read(pipe, &byte, 1, NULL, FOREVER) == OK);
    NEED(block_open(path, OPEN_READ, &b) == OK && res_unlock(HANDLE(b)) == OK);
    sleep_ms(FOREVER);
    return __LINE__;
}

static int number_in(const char *text)
{
    int number = 0;

    while (*text)
        number = number * 10 + *text++ - '0';
    return number;
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    const char *path = argv[2], *more = argv[3];
    switch (argv[1][0]) {
    case 'a': return all_calls(path);
    case 'n': return count(path, true, number_in(more));
    case 'N': return count(path, false, number_in(more));
    case 'h': return hold(path, more[0]);
    case 't': return take(path, 0);
    case 'w': return take(path, FOREVER);
    case 'k': return hold_two(path, argv[3]);
    }
    return -1;
}

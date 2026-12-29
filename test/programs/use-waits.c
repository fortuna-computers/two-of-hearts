/* Waits for streams and saves, in the way that the letter of the second argument says, with the path of the
 * third. Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define BAD ((void *)8)
#define COUNT 3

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

/* The test's streams 0 to 2. */
static Error open_three(char *path, Stream *s[COUNT], Wait waits[COUNT])
{
    size_t last = 0;
    Error e = OK;

    while (path[last + 1])
        last++;
    for (int i = 0; i < COUNT && e == OK; i++) {
        path[last] = (char)('0' + i);
        e = stream_open(path, OPEN_WRITE, &s[i], 0);
        waits[i] = (Wait){ HANDLE(s[i]), WAIT_READ, true };
    }
    return e;
}

static int several(char *path)
{
    static char full[64]; /* as much as each has room for */
    Stream *s[COUNT];
    Wait waits[COUNT];
    char text[4];

    NEED(open_three(path, s, waits) == OK);
    NEED(res_wait(waits, COUNT, 0) == ERROR_TIME_LIMIT);
    NEED(!waits[0].ready && !waits[1].ready && !waits[2].ready);
    NEED(res_wait(waits, COUNT, 20) == ERROR_TIME_LIMIT);
    NEED(stream_write(s[1], "abc", 3, NULL, 0) == OK);
    waits[0].ready = waits[2].ready = true;
    NEED(res_wait(waits, COUNT, FOREVER) == OK && !waits[0].ready && waits[1].ready && !waits[2].ready);
    NEED(res_wait(waits, COUNT, FOREVER) == OK && waits[1].ready); /* it took nothing */
    NEED(waits[1].handle == HANDLE(s[1]) && waits[1].wanted == WAIT_READ);
    NEED(stream_read(s[1], text, sizeof text, NULL, 0) == OK && same(text, "abc", 3));

    waits[0].wanted = waits[2].wanted = WAIT_WRITE;
    NEED(stream_write(s[0], full, sizeof full, NULL, 0) == OK);
    NEED(res_wait(waits, COUNT, FOREVER) == OK && !waits[0].ready && !waits[1].ready && waits[2].ready);
    NEED(res_wait(waits, 2, 20) == ERROR_TIME_LIMIT);
    NEED(stream_read(s[0], text, 1, NULL, 0) == OK);
    NEED(res_wait(waits, 2, FOREVER) == OK && waits[0].ready && !waits[1].ready);
    while (stream_read(s[0], text, sizeof text, NULL, 0) == OK)
        ;
    return 0;
}

static int limits(const char *path)
{
    static Wait waits[WAIT_MOST + 1];
    Stream *s;

    for (int i = 0; i <= WAIT_MOST; i++) {
        NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
        waits[i] = (Wait){ HANDLE(s), WAIT_READ, true };
    }
    NEED(res_wait(waits, WAIT_MOST + 1, 0) == ERROR_BAD_REQUEST && res_wait(waits, -1, 0) == ERROR_BAD_REQUEST);
    NEED(waits[0].ready);
    NEED(res_wait(waits, WAIT_MOST, 1) == ERROR_TIME_LIMIT && !waits[0].ready);
    waits[63].wanted = WAIT_WRITE;
    NEED(res_wait(waits, WAIT_MOST, 1) == OK && !waits[62].ready && waits[63].ready && waits[64].ready);
    waits[5] = waits[63]; /* the same twice */
    NEED(res_wait(waits, WAIT_MOST, 1) == OK && waits[5].ready && waits[63].ready);

    NEED(res_wait(NULL, 0, 0) == ERROR_TIME_LIMIT && res_wait(NULL, 0, 5) == ERROR_TIME_LIMIT);
    waits[1].wanted = (WaitFor)2;
    NEED(res_wait(waits, 2, 0) == ERROR_BAD_REQUEST);
    waits[1].wanted = WAIT_READ;
    NEED(stream_close((Stream *)waits[1].handle) == OK);
    waits[0].wanted = WAIT_WRITE;
    NEED(res_wait(waits, 2, 0) == ERROR_BAD_REQUEST && !waits[0].ready);
    NEED(res_wait(waits, 1, 0) == OK && waits[0].ready);
    return 0;
}

/* What isn't a stream. path: a file, empty. */
static int types(const char *path)
{
    Database *db;
    Block *b;
    Stream *s;
    Keys *keys;

    NEED(stream_open(path, OPEN_READ, &s, 0) == OK && block_open(path, OPEN_READ, &b) == OK);
    NEED(db_open("/tmp", OPEN_READ, &db, NULL, 0) == OK && db_keys_start(db, "", &keys) == OK);
    Wait waits[] = { { HANDLE(s), WAIT_READ, false }, { HANDLE(b), WAIT_READ, false } };
    NEED(res_wait(waits, 1, 0) == OK && waits[0].ready); /* a file is always ready */
    NEED(res_wait(waits, 2, 0) == ERROR_WRONG_TYPE && !waits[0].ready);
    waits[1].handle = HANDLE(db);
    NEED(res_wait(waits, 2, 0) == ERROR_WRONG_TYPE);
    waits[1].handle = (Handle *)keys;
    NEED(res_wait(waits, 2, 0) == ERROR_BAD_REQUEST);
    NEED(res_flush((Handle *)keys, NULL) == ERROR_BAD_REQUEST);
    NEED(stream_close(s) == OK && res_wait(waits, 1, 0) == ERROR_BAD_REQUEST);
    return 0;
}

/* Which one is ready, or the error, as a number below 0. */
static int wait_for_one(char *path)
{
    Stream *s[COUNT];
    Wait waits[COUNT];

    NEED(open_three(path, s, waits) == OK);
    LOG("waiting");
    Error e = res_wait(waits, COUNT, FOREVER);
    if (e != OK)
        return -(int)e;
    if (waits[0].ready && waits[1].ready && waits[2].ready)
        return -(int)stream_read(s[0], &(char){ 0 }, 1, NULL, 0);
    return waits[0].ready ? 0 : waits[1].ready ? 1 : 2;
}

/* path: a new TOML file. */
static int save(const char *path)
{
    Database *db, *other;
    Stream *text;
    Block *b;
    int64_t value;
    int line = 7;

    NEED(stream_open(path, OPEN_WRITE | OPEN_CREATE, &text, 0) == OK);
    NEED(stream_write(text, "a = 1\n", 6, NULL, 0) == OK);
    NEED(res_flush(HANDLE(text), &line) == OK && line == 0);
    NEED(res_flush(HANDLE(text), NULL) == OK && stream_close(text) == OK);
    NEED(res_flush(HANDLE(text), &line) == ERROR_BAD_REQUEST);

    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && db_open(path, OPEN_READ, &other, NULL, 0) == OK);
    NEED(db_set_int(db, "a", 2) == OK && db_get_int(other, "a", &value) == OK && value == 1);
    line = 7;
    NEED(res_flush(HANDLE(db), &line) == OK && line == 0);
    NEED(db_get_int(other, "a", &value) == OK && value == 2);

    /* As text, over the open database. */
    NEED(stream_open(path, OPEN_WRITE | OPEN_EMPTY, &text, 0) == OK);
    NEED(stream_write(text, "a = 3\nb = \n", 11, NULL, 0) == OK);
    NEED(res_flush(HANDLE(text), &line) == ERROR_BAD_TEXT && line == 2);
    NEED(stream_move(text, 10, FROM_START, NULL) == OK && stream_write(text, "4\n", 2, NULL, 0) == OK);
    NEED(res_flush(HANDLE(text), &line) == OK && line == 0);
    NEED(db_get_int(other, "b", &value) == OK && value == 4);
    NEED(block_open(path, OPEN_WRITE, &b) == OK && block_write(b, 4, "=", 1, NULL) == OK);
    NEED(res_flush(HANDLE(b), &line) == ERROR_BAD_TEXT && line == 1);
    NEED(block_write(b, 4, "5", 1, NULL) == OK && res_flush(HANDLE(b), &line) == OK && line == 0);
    NEED(db_get_int(other, "a", &value) == OK && value == 5);
    return 0;
}

static int crash(const char *path, char which)
{
    static const Wait constant = { NULL, WAIT_READ, false };
    Stream *s;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    switch (which) {
    case 'w': res_wait(BAD, 1, 0); break;
    case 'c': res_wait((Wait *)&constant, 1, 0); break;
    case 'f': res_flush(HANDLE(s), BAD); break;
    case 'l': res_lock(HANDLE(s), 0, BAD); break;
    }
    return __LINE__; /* it is still there */
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    char *path = argv[2];
    switch (argv[1][0]) {
    case 's': return several(path);
    case 'l': return limits(path);
    case 't': return types(path);
    case 'w': return wait_for_one(path);
    case 'f': return save(path);
    case 'c': return crash(path, argv[3][0]);
    }
    return -1;
}

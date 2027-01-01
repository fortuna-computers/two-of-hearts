/* Gives what it has open to another program, and takes what another gave, in the way that the letter of the second
 * argument says. Returns 0, or the line of the first thing that wasn't as it should, which it also logs. */
#include "resources.h"

#include <string.h> /* gcc-calls.c has these functions */

#define BAD ((void *)8)
#define SELF "/tmp/give.prog"
#define GO "/shared/go" /* the test writes here when a program that waits must go on */
#define LETTERS "/tmp/letters"
#define VALUES "/tmp/values.toml"
#define BLOCK "/shared/block"
#define PIPE "/shared/pipe"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

/* ---- Help ---- */

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static char *add_text(char *to, const char *text)
{
    while (*text)
        *to++ = *text++;
    *to = '\0';
    return to;
}

static bool same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* In the `shared` of this program. */
static const char *own(const char *inside)
{
    static char path[80];
    char digits[12], *at = digits + sizeof digits - 1;
    int number = process_own()->number;

    *at = '\0';
    do
        *--at = (char)('0' + number % 10);
    while ((number /= 10));
    add_text(add_text(add_text(add_text(path, "/proc/"), at), "/shared/"), inside);
    return path;
}

/* "own": x in the own `shared`. */
static const char *path_from(const char *argument)
{
    return same(argument, "own") ? own("x") : argument;
}

static bool wait_go(void)
{
    Stream *go;
    char letter;

    if (stream_open(GO, OPEN_READ, &go, 0) != OK)
        return false;
    LOG("waiting");
    return stream_read(go, &letter, 1, NULL, FOREVER) == OK && stream_close(go) == OK;
}

static bool reads(Stream *s, char expected)
{
    char letter = '\0';

    return stream_read(s, &letter, 1, NULL, FOREVER) == OK && letter == expected;
}

static bool path_is(Handle *handle, const char *path)
{
    char text[80];
    ResourceInfo info = { .path = text, .path_size = sizeof text };

    return res_info(handle, &info) == OK && same(text, path);
}

/* ---- Two programs ---- */

/* Opens what this letter says, uses it, gives it at this path and closes its own. */
static int give(char what, const char *path)
{
    Stream *s;
    Block *b;
    Database *db;
    void *memory;

    switch (what) {
    case 'f':
        NEED(stream_open(LETTERS, OPEN_WRITE, &s, 0) == OK && reads(s, 'a') && reads(s, 'b'));
        NEED(res_give(HANDLE(s), path) == OK && stream_close(s) == OK);
        return 0;
    case 'p':
        NEED(stream_open(PIPE, OPEN_WRITE, &s, 0) == OK && stream_write(s, "1", 1, NULL, 0) == OK);
        NEED(res_give(HANDLE(s), path) == OK && stream_close(s) == OK);
        return 0;
    case 'd':
        NEED(db_open(VALUES, OPEN_WRITE, &db, NULL, 0) == OK && db_set_int(db, "b", 2) == OK);
        NEED(res_give(HANDLE(db), path) == OK && db_close(db) == OK);
        return 0;
    case 'b':
        NEED(block_open(BLOCK, OPEN_WRITE, &b) == OK && block_map(b, &memory) == OK);
        *(volatile char *)memory = 'G';
        NEED(res_give(HANDLE(b), path) == OK);
        LOG("waiting");
        while (((volatile char *)memory)[1] != 'T')
            sleep_ms(1);
        NEED(block_close(b) == OK);
        return 0;
    }
    return fail(__LINE__);
}

/* Takes it, and uses it. */
static int take(char what, const char *path)
{
    Stream *s;
    Block *b;
    Database *db;
    void *memory;
    int64_t number;

    switch (what) {
    case 'f':
        NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && path_is(HANDLE(s), LETTERS));
        NEED(reads(s, 'c') && stream_write(s, "D", 1, NULL, 0) == OK && stream_close(s) == OK);
        break;
    case 'p':
        NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && path_is(HANDLE(s), PIPE));
        NEED(stream_write(s, "2", 1, NULL, 0) == OK && stream_close(s) == OK);
        break;
    case 'd':
        NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == OK && path_is(HANDLE(db), VALUES));
        NEED(db_get_int(db, "b", &number) == OK && number == 2); /* not saved yet */
        NEED(db_set_int(db, "c", 3) == OK && db_close(db) == OK);
        break;
    case 'b':
        NEED(block_open(path, OPEN_WRITE, &b) == OK && path_is(HANDLE(b), BLOCK) && block_map(b, &memory) == OK);
        NEED(*(volatile char *)memory == 'G');
        ((volatile char *)memory)[1] = 'T';
        NEED(block_close(b) == OK);
        break;
    default:
        return fail(__LINE__);
    }
    NEED(stream_open(path, OPEN_READ, &s, 0) == ERROR_FILE_NOT_FOUND && !s);
    return 0;
}

/* Gives in its own `shared`, and then ends in this way: 'f' or 'c', a crash. */
static int give_and_end(char what, char how)
{
    int line = give(what, own("x"));

    if (line)
        return line;
    if (!wait_go())
        return fail(__LINE__);
    if (how == 'c')
        *(volatile int *)BAD = 1;
    return 0;
}

/* ---- One program ---- */

static int give_errors(void)
{
    Stream *s, *closed;
    Database *db;
    Keys *keys;
    const char *path = own("x");

    NEED(stream_open(LETTERS, OPEN_READ, &s, 0) == OK && stream_open(LETTERS, OPEN_READ, &closed, 0) == OK);
    NEED(stream_close(closed) == OK && res_give(HANDLE(closed), path) == ERROR_BAD_REQUEST);
    NEED(res_give(NULL, path) == ERROR_BAD_REQUEST && res_give(HANDLE((Stream *)-1), path) == ERROR_BAD_REQUEST);
    NEED(db_open("/shared", OPEN_READ, &db, NULL, 0) == OK && db_keys_start(db, "", &keys) == OK);
    NEED(res_give((Handle *)keys, path) == ERROR_WRONG_TYPE);
    db_keys_end(keys);
    NEED(db_close(db) == OK);

    NEED(res_give(HANDLE(s), PIPE) == ERROR_FILE_EXISTS && res_give(HANDLE(s), LETTERS) == ERROR_NOT_SUPPORTED);
    NEED(res_give(HANDLE(s), "/tmp/new") == ERROR_NOT_SUPPORTED && res_give(HANDLE(s), "/new") == ERROR_NOT_SUPPORTED);
    NEED(res_give(HANDLE(s), "/shared/none/x") == ERROR_FILE_NOT_FOUND);
    NEED(res_give(HANDLE(s), PIPE "/x") == ERROR_FILE_NOT_FOLDER);
    NEED(res_give(HANDLE(s), "/shared/pty/x") == ERROR_NOT_SUPPORTED);
    NEED(res_give(HANDLE(s), "/shared/..") == ERROR_FILE_BAD_NAME && res_give(HANDLE(s), "x") == ERROR_FILE_BAD_NAME);
    NEED(res_give(HANDLE(s), "") == ERROR_FILE_BAD_NAME && res_give(HANDLE(s), "/") == ERROR_FILE_BAD_NAME);
    NEED(res_give(HANDLE(s), "shared/x") == ERROR_FILE_BAD_NAME);

    NEED(res_give(HANDLE(s), path) == OK && res_give(HANDLE(s), path) == ERROR_FILE_EXISTS);
    NEED(stream_close(s) == OK && stream_open(path, OPEN_READ, &s, 0) == OK && reads(s, 'a'));
    NEED(res_give(HANDLE(s), "//shared//x/") == OK && stream_close(s) == OK);
    NEED(stream_open("/shared/x", OPEN_READ, &s, 0) == OK && reads(s, 'b') && stream_close(s) == OK);
    return 0;
}

/* After each error it is still there. */
static int take_errors(void)
{
    Stream *s, *other;
    Block *b = BAD;
    Database *db = BAD;
    const char *path = own("x");

    NEED(stream_open(LETTERS, OPEN_READ, &s, 0) == OK && res_give(HANDLE(s), path) == OK);
    NEED(block_open(path, OPEN_READ, &b) == ERROR_WRONG_TYPE && !b);
    NEED(db_open(path, OPEN_READ, &db, NULL, 0) == ERROR_WRONG_TYPE && !db);
    NEED(stream_open(path, OPEN_WRITE, &other, 0) == ERROR_FILE_READ_ONLY && !other);
    NEED(stream_open(path, OPEN_WRITE | OPEN_NEW, &other, 0) == ERROR_FILE_EXISTS);
    NEED(stream_open(path, OPEN_READ, &other, 0) == OK && reads(other, 'a') && reads(s, 'b'));
    NEED(stream_close(other) == OK && stream_close(s) == OK);

    NEED(stream_open(LETTERS, OPEN_WRITE, &s, 0) == OK && res_give(HANDLE(s), path) == OK);
    NEED(stream_open(path, OPEN_WRITE | OPEN_EMPTY, &other, 0) == ERROR_NOT_SUPPORTED);
    NEED(stream_open(path, OPEN_WRITE | OPEN_END, &other, 0) == ERROR_NOT_SUPPORTED);
    NEED(stream_open(path, OPEN_WRITE | OPEN_CREATE, &other, 0) == OK && stream_close(other) == OK);
    NEED(stream_close(s) == OK);

    NEED(block_open(LETTERS, OPEN_READ, &b) == OK && res_give(HANDLE(b), path) == OK && block_close(b) == OK);
    NEED(stream_open(path, OPEN_READ, &s, 0) == ERROR_WRONG_TYPE);
    NEED(block_open(path, OPEN_WRITE, &b) == ERROR_FILE_READ_ONLY && !b);
    NEED(block_open(path, OPEN_READ, &b) == OK && block_close(b) == OK);

    NEED(db_open(VALUES, OPEN_READ, &db, NULL, 0) == OK && res_give(HANDLE(db), path) == OK && db_close(db) == OK);
    NEED(stream_open(path, OPEN_READ, &s, 0) == ERROR_WRONG_TYPE);
    NEED(db_open(path, OPEN_WRITE, &db, NULL, 0) == ERROR_FILE_READ_ONLY && !db);
    NEED(db_open(path, OPEN_READ, &db, NULL, 0) == OK && db_close(db) == OK);
    return 0;
}

static int start_child(Handle *handle)
{
    const char *args[] = { "give", "i", "", "", NULL };
    int number;

    return process_start(&(ProcessDescription){ .path = SELF, .args = args,
                                                .resources = &(InheritedResource){ "file", handle },
                                                .resource_count = 1 }, &number);
}

static int inherited(void)
{
    Stream *s;

    NEED(get_inherited_stream("file", &s) == OK && reads(s, 'e') && path_is(HANDLE(s), LETTERS));
    LOG("child done");
    return 0;
}

static int many_ways(void)
{
    static char paths[3][80];
    Stream *s, *taken[3];
    char letter;

    /* The writing end, opened without OPEN_WRITE. */
    NEED(stream_open(PIPE, OPEN_WRITE, &s, 0) == OK && res_give(HANDLE(s), own("x")) == OK);
    NEED(stream_open(own("x"), OPEN_READ, taken, 0) == OK);
    NEED(stream_read(taken[0], &letter, 1, NULL, 0) == ERROR_BAD_REQUEST);
    NEED(stream_close(taken[0]) == OK && stream_close(s) == OK);

    /* Three names for the same. */
    NEED(stream_open(LETTERS, OPEN_READ, &s, 0) == OK);
    for (int i = 0; i < 3; i++) {
        add_text(paths[i], own((char[]){ (char)('1' + i), '\0' }));
        NEED(res_give(HANDLE(s), paths[i]) == OK);
    }
    NEED(stream_close(s) == OK);
    for (int i = 0; i < 3; i++)
        NEED(stream_open(paths[i], OPEN_READ, &taken[i], 0) == OK && reads(taken[i], (char)('a' + i)));
    NEED(stream_close(taken[0]) == OK && stream_close(taken[1]) == OK);

    /* Who took it gives it again, and to a child. */
    NEED(res_give(HANDLE(taken[2]), paths[0]) == OK && stream_close(taken[2]) == OK);
    NEED(stream_open(paths[0], OPEN_READ, &s, 0) == OK && reads(s, 'd') && path_is(HANDLE(s), LETTERS));
    NEED(start_child(HANDLE(s)) == OK && stream_close(s) == OK);
    return 0;
}

static int crash(void)
{
    Stream *s;

    NEED(stream_open(LETTERS, OPEN_READ, &s, 0) == OK);
    res_give(HANDLE(s), BAD);
    return __LINE__; /* it is still there */
}

/* There is no memory when it goes on. */
static int no_memory(void)
{
    Stream *s;

    NEED(stream_open(LETTERS, OPEN_READ, &s, 0) == OK && wait_go());
    NEED(res_give(HANDLE(s), "/shared/x") == ERROR_NO_MEMORY);
    NEED(reads(s, 'a'));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    switch (argv[1][0]) {
    case 'g': return give(argv[2][0], path_from(argv[3]));
    case 't': return wait_go() ? take(argv[2][0], path_from(argv[3])) : fail(__LINE__);
    case 'e': return give_and_end(argv[2][0], argv[3][0]);
    case 'G': return give_errors();
    case 'T': return take_errors();
    case 'w': return many_ways();
    case 'i': return inherited();
    case 'c': return crash();
    case 'm': return no_memory();
    }
    return -1;
}

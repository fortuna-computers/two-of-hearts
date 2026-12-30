/* Uses streams, at the paths of its other arguments, in the way that the letter of the second one says.
 * Returns 0, or the line of the first thing that wasn't as it should. */
#include "resources.h"

#define BAD ((void *)8)
#define MANY 100
#ifdef __riscv
#define ROUNDS 5000 /* 70,000 take 9 s there */
#else
#define ROUNDS 70000 /* more than the count of a place has room for */
#endif
#define LEVELS 31    /* of lists: as deep as a database can be */

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

static Stream *handle(long number)
{
    return (Stream *)number;
}

static size_t length_of(const char *text)
{
    size_t length = 0;

    while (text[length])
        length++;
    return length;
}

static bool same(const char *a, const char *b, size_t size)
{
    while (size > 0 && *a++ == *b++)
        size--;
    return size == 0;
}

/* A stream of bytes. */
static int bytes(const char *path)
{
    Stream *s;
    char text[8];
    size_t got = 9;
    uint64_t position;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK && s);
    NEED(stream_write(s, "hello", 5, &got, 0) == OK && got == 5);
    NEED(stream_read(s, text, sizeof text, &got, FOREVER) == OK && got == 5 && same(text, "hello", 5));
    NEED(stream_read(s, text, sizeof text, &got, 0) == ERROR_TIME_LIMIT && got == 0);
    NEED(stream_read(s, text, sizeof text, NULL, 20) == ERROR_TIME_LIMIT);
    NEED(stream_write(s, "again", 5, NULL, 0) == OK);
    NEED(stream_read_from(s, text, 2, NULL, NULL, 0, 0) == OK && same(text, "ag", 2));
    NEED(stream_read(s, NULL, 0, &got, 0) == OK && got == 0);
    NEED(stream_move(s, 0, FROM_START, &position) == ERROR_NOT_SUPPORTED);
    NEED(stream_read(s, text, sizeof text, NULL, 0) == OK);
    NEED(stream_close(s) == OK);

    s = BAD;
    NEED(stream_open("/dev/test/none", OPEN_READ, &s, 0) == ERROR_FILE_NOT_FOUND && !s);
    NEED(stream_open("/none", OPEN_READ, &s, 0) == ERROR_FILE_NOT_FOUND && !s);
    NEED(stream_open("none", OPEN_READ, &s, 0) == ERROR_FILE_BAD_NAME && !s);
    NEED(stream_open("", OPEN_READ, &s, 0) == ERROR_FILE_BAD_NAME && !s);
    NEED(stream_open("/tmp", OPEN_READ, &s, 0) == ERROR_WRONG_TYPE && !s);
    NEED(stream_open(path, OPEN_EMPTY, &s, 0) == ERROR_BAD_REQUEST && !s);
    return 0;
}

/* One that takes all, and has nothing. */
static int null(const char *path)
{
    static char data[10000];
    Stream *s;
    size_t got = 9;

    NEED(stream_open(path, OPEN_WRITE, &s, FOREVER) == OK);
    NEED(stream_write(s, data, sizeof data, &got, 0) == OK && got == sizeof data);
    NEED(stream_read(s, data, sizeof data, &got, FOREVER) == ERROR_STREAM_END && got == 0);
    NEED(stream_close(s) == OK);
    NEED(stream_open(path, OPEN_READ, &s, FOREVER) == OK);
    NEED(stream_write(s, data, 1, &got, 0) == ERROR_FILE_READ_ONLY && got == 0);
    return 0; /* left open */
}

/* Messages: who sent them is the number of this program. */
static int messages(const char *path)
{
    Stream *s;
    char text[8], sender[SENDER_SIZE];
    size_t got;
    int number = 0;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    NEED(stream_write(s, "one", 3, NULL, 0) == OK && stream_write(s, NULL, 0, NULL, 0) == OK);
    NEED(stream_read_from(s, text, 2, &got, sender, sizeof sender, 0) == ERROR_STREAM_MESSAGE_TOO_LONG);
    NEED(got == 3);
    NEED(stream_read_from(s, text, sizeof text, &got, sender, sizeof sender - 1, 0) == ERROR_BAD_REQUEST);
    NEED(got == 0);
    NEED(stream_read_from(s, text, sizeof text, &got, sender, sizeof sender, 0) == OK && got == 3);
    NEED(same(text, "one", 3));
    for (const char *digit = sender; *digit; digit++)
        number = number * 10 + *digit - '0';
    NEED(number == process_own()->number);
    NEED(stream_read(s, text, sizeof text, &got, 0) == OK && got == 0); /* the empty one */
    return 0;
}

static int file(const char *path)
{
    Stream *s;
    char text[8];
    size_t got;
    uint64_t position = 0;
    const int64_t far = 5LL << 32;

    NEED(stream_open(path, OPEN_WRITE | OPEN_NEW, &s, 0) == OK);
    NEED(stream_write(s, "0123456789", 10, NULL, 0) == OK);
    NEED(stream_move(s, -4, FROM_HERE, &position) == OK && position == 6);
    NEED(stream_read(s, text, 2, &got, 0) == OK && got == 2 && same(text, "67", 2));
    NEED(stream_move(s, -1, FROM_END, NULL) == OK);
    NEED(stream_read(s, text, sizeof text, &got, 0) == OK && got == 1 && text[0] == '9');
    NEED(stream_read(s, text, sizeof text, &got, 0) == ERROR_STREAM_END && got == 0);
    NEED(stream_move(s, far, FROM_START, &position) == OK && position == (uint64_t)far);
    NEED(stream_move(s, 3 - far, FROM_HERE, &position) == OK && position == 3);
    position = 77;
    NEED(stream_move(s, -4, FROM_HERE, &position) == ERROR_BAD_REQUEST && position == 77);
    NEED(stream_move(s, 0, (MoveFrom)3, &position) == ERROR_BAD_REQUEST);
    NEED(stream_move(s, 0, FROM_HERE, &position) == OK && position == 3);
    NEED(stream_close(s) == OK);
    NEED(stream_open(path, OPEN_WRITE | OPEN_NEW, &s, 0) != OK && !s);
    NEED(stream_open(path, OPEN_READ, &s, 0) == OK);
    NEED(stream_read(s, text, 4, &got, 0) == OK && got == 4 && same(text, "0123", 4));
    return 0;
}

/* Every call says that it isn't open. */
static bool is_wrong(long number)
{
    Stream *s = handle(number);
    char text[4], sender[SENDER_SIZE];
    size_t got = 9;
    uint64_t position;

    return stream_read(s, text, sizeof text, &got, FOREVER) == ERROR_BAD_REQUEST && got == 0 &&
           stream_read_from(s, text, sizeof text, NULL, sender, sizeof sender, 0) == ERROR_BAD_REQUEST &&
           stream_write(s, text, sizeof text, NULL, FOREVER) == ERROR_BAD_REQUEST &&
           stream_move(s, 0, FROM_HERE, &position) == ERROR_BAD_REQUEST &&
           stream_close(s) == ERROR_BAD_REQUEST;
}

static int handles(const char *path)
{
    Stream *first, *second, *again;

    NEED(is_wrong(0) && is_wrong(-1) && is_wrong(1) && is_wrong(0x10000)); /* nothing was opened yet */
    NEED(stream_open(path, OPEN_WRITE, &first, 0) == OK);
    NEED(stream_open(path, OPEN_WRITE, &second, 0) == OK && second != first);
    const long numbers[] = { 0, -1, 1, 0x7fffffff, (long)first + 0x10000, (long)first + 2,
                             (long)first & 0xffff, (long)&first };
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; i++)
        NEED(is_wrong(numbers[i]));
#if __SIZEOF_LONG__ == 8
    NEED(is_wrong((long)first + (1L << 32)));
#endif
    NEED(stream_close(first) == OK && is_wrong((long)first));
    NEED(stream_open(path, OPEN_WRITE, &again, 0) == OK);
    NEED(((long)again & 0xffff) == ((long)first & 0xffff) && again != first); /* the same place */
    NEED(is_wrong((long)first));
    NEED(stream_write(again, "x", 1, NULL, 0) == OK && stream_write(second, "y", 1, NULL, 0) == OK);
    NEED(stream_read(second, (char[2]){ 0 }, 2, NULL, 0) == OK);
    return 0;
}

static int many_times(const char *path)
{
    Stream *first, *s;
    bool came_again = false;

    NEED(stream_open(path, OPEN_READ, &first, 0) == OK && stream_close(first) == OK);
    for (int i = 0; i < ROUNDS; i++) {
        NEED(stream_open(path, OPEN_READ, &s, 0) == OK && s);
        came_again = came_again || s == first;
        NEED(stream_close(s) == OK && stream_close(s) == ERROR_BAD_REQUEST);
    }
    NEED(came_again == (ROUNDS > UINT16_MAX));
    return 0;
}

/* Ends in the way that the next letter says: finished, by exit, crashed, or to be stopped. */
static int end(char how)
{
    if (how == 'e')
        program_exit(0);
    if (how == 'c')
        *(volatile int *)BAD = 1;
    if (how == 's') {
        LOG("waiting");
        sleep_ms(FOREVER);
    }
    return 0;
}

static int leave_open(const char *path, char how)
{
    Stream *s;

    for (int i = 0; i < MANY; i++)
        NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    return end(how);
}

/* What it writes is saved when it closes. */
static int leave_written(const char *path, char how, const char *text)
{
    Stream *s;

    NEED(stream_open(path, OPEN_WRITE | OPEN_EMPTY, &s, 0) == OK);
    NEED(stream_write(s, text, length_of(text), NULL, 0) == OK);
    return end(how);
}

/* Returns the error of a wait that has no limit. */
static int wait_to_read(const char *path)
{
    Stream *s;
    char text[8];

    NEED(stream_open(path, OPEN_READ, &s, 0) == OK);
    LOG("waiting");
    return stream_read(s, text, sizeof text, NULL, FOREVER);
}

/* What takes long to open, such as a connection. */
static int wait_to_open(const char *path)
{
    Stream *s;

    return stream_open(path, OPEN_WRITE, &s, FOREVER);
}

static int wait_to_write(const char *path)
{
    static char data[1000];
    Stream *s;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    LOG("waiting");
    return stream_write(s, data, sizeof data, NULL, FOREVER);
}

/* Bad addresses. The stream has "abc" in it. */
static int crash(const char *path, char which)
{
    Stream *s;
    char text[4], sender[SENDER_SIZE];
    size_t got;

    NEED(stream_open(path, OPEN_WRITE, &s, 0) == OK);
    switch (which) {
    case 'p': stream_open(BAD, OPEN_READ, &s, 0); break;
    case 'o': stream_open(path, OPEN_READ, BAD, 0); break;
    case 'n': stream_open("/none", OPEN_READ, BAD, 0); break;
    case 'r': stream_read(s, BAD, 1, &got, 0); break;
    case 'R': stream_read(s, (void *)bytes, 1, &got, 0); break;
    case 'z': stream_read(s, text, (size_t)-1, &got, 0); break;
    case 'g': stream_read(s, text, 1, BAD, 0); break;
    case 'f': kernel_call(CALL_STREAM_READ_FROM, (long)s, 8, 0, 0, 0, 0); break;
    case 't': stream_read_from(s, BAD, 1, &got, sender, sizeof sender, 0); break;
    case 's': stream_read_from(s, text, 1, &got, BAD, sizeof sender, 0); break;
    case 'G': stream_read_from(s, text, 1, BAD, sender, sizeof sender, 0); break;
    case 'w': stream_write(s, BAD, 1, &got, 0); break;
    case 'W': stream_write(s, "d", 1, BAD, 0); break;
    case 'm': stream_move(s, 0, FROM_HERE, BAD); break;
    }
    return __LINE__; /* it is still there */
}

/* The most work for the kernel in one call: the text of a database, as deep as it can be. */
static int deep(const char *path)
{
    static char text[4 + 2 * LEVELS + 1] = "a = ";
    Stream *s;

    for (int i = 0; i < LEVELS; i++) {
        text[4 + i] = '[';
        text[4 + LEVELS + i] = ']';
    }
    NEED(stream_open(path, OPEN_WRITE | OPEN_EMPTY, &s, 0) == OK);
    NEED(stream_write(s, text, sizeof text - 1, NULL, 0) == OK && stream_close(s) == OK);
    NEED(stream_open(path, OPEN_READ, &s, 0) == OK);
    NEED(stream_read(s, text, sizeof text, NULL, 0) == OK && stream_close(s) == OK);
    return end('s');
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return -1;
    const char *path = argv[2], *more = argv[3];
    switch (argv[1][0]) {
    case 'b': return bytes(path);
    case '0': return null(path);
    case 'm': return messages(path);
    case 'f': return file(path);
    case 'h': return handles(path);
    case 't': return many_times(path);
    case 'o': return leave_open(path, more[0]);
    case 's': return leave_written(path, more[0], more + 1);
    case 'r': return wait_to_read(path);
    case 'n': return wait_to_open(path);
    case 'w': return wait_to_write(path);
    case 'c': return crash(path, more[0]);
    case 'd': return deep(path);
    }
    return -1;
}
